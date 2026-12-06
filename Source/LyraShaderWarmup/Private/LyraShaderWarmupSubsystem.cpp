#include "LyraShaderWarmupSubsystem.h"

#include "CommonUIExtensions.h"
#include "Components/PrimitiveComponent.h"
#include "DynamicRHI.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PipelineStateCache.h"
#include "RHIGlobals.h"
#include "ShaderPipelineCache.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LyraShaderWarmupSubsystem)

IMPLEMENT_MODULE(FDefaultModuleImpl, LyraShaderWarmup)

DEFINE_LOG_CATEGORY_STATIC(LogLyraShaderWarmup, Log, All);

#define LOCTEXT_NAMESPACE "LyraShaderWarmup"

namespace
{
	constexpr int32 WarmupZOrder = 20000;
	constexpr double MinimumDisplaySeconds = 1.0;
	constexpr double QuietSeconds = 0.35;
	constexpr double TimeoutSeconds = 180.0;
	const TCHAR* RecompileSwitch = TEXT("LyraRecompileShaders");

	FString GetCompletionPath()
	{
		return FPaths::ProjectSavedDir() / TEXT("ShaderWarmup.txt");
	}

	FString GetCacheFingerprint()
	{
		FString ProjectVersion;
		GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), ProjectVersion, GGameIni);
		return FString::Printf(TEXT("1|%s|%s|%u|%s|%s|%d"), *ProjectVersion, FApp::GetBuildVersion(),
			static_cast<uint32>(GMaxRHIShaderPlatform), *GRHIAdapterName, *GRHIAdapterInternalDriverVersion,
			FShaderPipelineCache::GetGameVersionForPSOFileCache());
	}
}

bool ULyraShaderWarmupSubsystem::IsSupported()
{
	return FApp::CanEverRender() && GDynamicRHI && (PipelineStateCache::IsPSOPrecachingEnabled() || GRHISupportsPipelineFileCache);
}

bool ULyraShaderWarmupSubsystem::RestartForRecompile()
{
#if PLATFORM_WINDOWS
	if (GIsEditor || !FPlatformProperties::RequiresCookedData() || !GRHISupportsPipelineFileCache)
	{
		return false;
	}

	// UE remembers compiled file-cache hashes for the lifetime of the process.
	FShaderPipelineCache::SavePipelineFileCache(FPipelineFileCacheManager::SaveMode::Incremental);
	const FString Executable = FPlatformProcess::ExecutablePath();
	FString Args = FString::Printf(TEXT("-%s"), RecompileSwitch);
	for (const TCHAR* RHISwitch : { TEXT("dx12"), TEXT("d3d12"), TEXT("dx11"), TEXT("d3d11"), TEXT("vulkan") })
	{
		if (FParse::Param(FCommandLine::Get(), RHISwitch))
		{
			Args += FString::Printf(TEXT(" -%s"), RHISwitch);
		}
	}
	FString UserDir;
	if (FParse::Value(FCommandLine::Get(), TEXT("UserDir="), UserDir))
	{
		Args += FString::Printf(TEXT(" -UserDir=\"%s\""), *UserDir);
	}
	FProcHandle Process = FPlatformProcess::CreateProc(*Executable, *Args, true, false, false, nullptr, 0, FPlatformProcess::BaseDir(), nullptr);
	if (Process.IsValid())
	{
		FPlatformProcess::CloseProc(Process);
		FPlatformMisc::RequestExit(false);
		return true;
	}

	UE_LOG(LogLyraShaderWarmup, Warning, TEXT("Could not restart the game for PSO recompilation. Reopening the local cache in this session."));
#endif
	return false;
}

bool ULyraShaderWarmupSubsystem::RequestRecompile()
{
	if (!IsSupported() || bRecompileRequested || Overlay.IsValid())
	{
		return false;
	}

	bRecompileRequested = true;
	return true;
}

bool ULyraShaderWarmupSubsystem::StartForFrontend(UWorld& World, FSimpleDelegate OnFinished)
{
	UGameViewportClient* GameViewport = GetGameInstance()->GetGameViewportClient();
	if (!GameViewport || Overlay.IsValid() || !IsSupported())
	{
		return false;
	}

	bRecompile = bRecompileRequested || (!bFinishedThisSession && !GIsEditor && FParse::Param(FCommandLine::Get(), RecompileSwitch));
	bRecompileRequested = false;
	if (!bRecompile && bFinishedThisSession)
	{
		return false;
	}

	CacheFingerprint.Reset();
	if (!GIsEditor)
	{
		CacheFingerprint = GetCacheFingerprint();
		FString CompletedFingerprint;
		if (!bRecompile && FFileHelper::LoadFileToString(CompletedFingerprint, *GetCompletionPath()) && CompletedFingerprint == CacheFingerprint)
		{
			bFinishedThisSession = true;
			UE_LOG(LogLyraShaderWarmup, Display, TEXT("First-run PSO warmup already completed for this build and adapter."));
			return false;
		}
	}

	WarmupWorld = &World;
	Viewport = GameViewport;
	Completion = MoveTemp(OnFinished);
	StartTime = FPlatformTime::Seconds();
	CollectionTime = 0.0;
	IdleSince = 0.0;
	PeakPending = 0;
	FrontendComponents = 0;
	bCollected = false;
	bReplayStarted = false;
	bReplayOpened = false;

	const TSharedRef<SWidget> ProgressOverlay = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(0.012f, 0.018f, 0.028f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Padding(32.0f)
		[
			SNew(SBox)
			.WidthOverride(360.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, 0.0f, 0.0f, 18.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CompilingShaders", "着色器编译中"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 24))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(12.0f)
					[
						SAssignNew(ProgressBar, SProgressBar)
						.FillColorAndOpacity(FLinearColor(0.18f, 0.62f, 1.0f))
					]
				]
			]
		];
	Overlay = ProgressOverlay;
	GameViewport->AddViewportWidgetContent(ProgressOverlay, WarmupZOrder);

	for (ULocalPlayer* Player : GetGameInstance()->GetLocalPlayers())
	{
		InputTokens.Add(Player, UCommonUIExtensions::SuspendInputForPlayer(Player, TEXT("ShaderWarmup")));
	}

	if (GRHISupportsPipelineFileCache)
	{
		FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Fast);
	}

	UE_LOG(LogLyraShaderWarmup, Display, TEXT("%s PSO warmup started."), bRecompile ? TEXT("Manual") : TEXT("First-run"));
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::TickWarmup));
	return true;
}

void ULyraShaderWarmupSubsystem::CollectFrontendPSOs(UWorld& World)
{
	if (!PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}

	for (TActorIterator<AActor> Actor(&World); Actor; ++Actor)
	{
		TInlineComponentArray<UPrimitiveComponent*> Components(*Actor);
		for (UPrimitiveComponent* Component : Components)
		{
			if (Component->IsRegistered())
			{
				Component->PrecachePSOs();
				++FrontendComponents;
			}
		}
	}
}

bool ULyraShaderWarmupSubsystem::TickWarmup(float DeltaTime)
{
	UWorld* World = WarmupWorld.Get();
	UGameViewportClient* GameViewport = Viewport.Get();
	if (!World || !GameViewport)
	{
		TickHandle.Reset();
		Cancel();
		return false;
	}

	const double Now = FPlatformTime::Seconds();
	const bool bTimedOut = Now - StartTime >= TimeoutSeconds;
	if (!bCollected && !GameViewport->bDisableWorldRendering)
	{
		CollectFrontendPSOs(*World);
		bCollected = true;
		CollectionTime = Now;
	}

	uint32 Pending = FShaderPipelineCache::NumPrecompilesRemaining();
	// Wait for any active cache task before reopening the recorded local PSO cache.
	if (bRecompile && !bReplayStarted && bCollected && Pending == 0 && Now - CollectionTime >= QuietSeconds)
	{
		bReplayStarted = true;
		if (GRHISupportsPipelineFileCache && !GIsEditor)
		{
			FShaderPipelineCache::CloseUserPipelineFileCache();
			bReplayOpened = FShaderPipelineCache::OpenUserPipelineFileCache(GMaxRHIShaderPlatform);
			Pending = FShaderPipelineCache::NumPrecompilesRemaining();
		}
	}

	PeakPending = FMath::Max(PeakPending, Pending);
	if (Pending != 0 || !bCollected || (bRecompile && !bReplayStarted))
	{
		IdleSince = 0.0;
	}
	else if (IdleSince == 0.0)
	{
		IdleSince = Now;
	}

	if (!bTimedOut && (!bCollected || Now - CollectionTime < MinimumDisplaySeconds || IdleSince == 0.0 || Now - IdleSince < QuietSeconds))
	{
		if (PeakPending > 0)
		{
			ProgressBar->SetPercent(FMath::Min(0.99f, 1.0f - static_cast<float>(Pending) / PeakPending));
		}
		return true;
	}

	if (bTimedOut)
	{
		UE_LOG(LogLyraShaderWarmup, Warning, TEXT("PSO warmup timed out with %u remaining. Returning to the main menu."), Pending);
	}
	else
	{
		bFinishedThisSession = true;
		if (!CacheFingerprint.IsEmpty() && !FFileHelper::SaveStringToFile(CacheFingerprint, *GetCompletionPath()))
		{
			UE_LOG(LogLyraShaderWarmup, Warning, TEXT("Could not save the first-run PSO warmup result."));
		}
		UE_LOG(LogLyraShaderWarmup, Display, TEXT("%s PSO warmup completed. Components: %u. Peak queued: %u. Reopened user cache: %s."),
			bRecompile ? TEXT("Manual") : TEXT("First-run"), FrontendComponents, PeakPending, bReplayOpened ? TEXT("yes") : TEXT("no"));
	}

	TickHandle.Reset();
	FSimpleDelegate OnFinished = MoveTemp(Completion);
	StopWarmup();
	OnFinished.ExecuteIfBound();
	return false;
}

void ULyraShaderWarmupSubsystem::StopWarmup()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	if (Overlay.IsValid())
	{
		if (UGameViewportClient* GameViewport = Viewport.Get())
		{
			GameViewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
		if (GRHISupportsPipelineFileCache)
		{
			FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Background);
		}
	}

	for (const TPair<TWeakObjectPtr<ULocalPlayer>, FName>& PlayerToken : InputTokens)
	{
		if (ULocalPlayer* Player = PlayerToken.Key.Get())
		{
			UCommonUIExtensions::ResumeInputForPlayer(Player, PlayerToken.Value);
		}
	}
	InputTokens.Empty();
	ProgressBar.Reset();
	Overlay.Reset();
	Viewport.Reset();
	WarmupWorld.Reset();
}

void ULyraShaderWarmupSubsystem::Cancel()
{
	StopWarmup();
	Completion.Unbind();
}

void ULyraShaderWarmupSubsystem::Deinitialize()
{
	Cancel();
	Super::Deinitialize();
}

#undef LOCTEXT_NAMESPACE
