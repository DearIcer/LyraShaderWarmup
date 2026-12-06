#pragma once

#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "LyraShaderWarmupSubsystem.generated.h"

class SProgressBar;
class SWidget;
class UGameViewportClient;
class ULocalPlayer;

UCLASS()
class LYRASHADERWARMUP_API ULyraShaderWarmupSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static bool IsSupported();
	bool RestartForRecompile();
	bool RequestRecompile();
	bool StartForFrontend(UWorld& World, FSimpleDelegate OnFinished);
	void Cancel();
	virtual void Deinitialize() override;

private:
	bool TickWarmup(float DeltaTime);
	void CollectFrontendPSOs(UWorld& World);
	void StopWarmup();

	FTSTicker::FDelegateHandle TickHandle;
	TWeakObjectPtr<UWorld> WarmupWorld;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	TMap<TWeakObjectPtr<ULocalPlayer>, FName> InputTokens;
	TSharedPtr<SWidget> Overlay;
	TSharedPtr<SProgressBar> ProgressBar;
	FSimpleDelegate Completion;
	FString CacheFingerprint;
	double StartTime = 0.0;
	double CollectionTime = 0.0;
	double IdleSince = 0.0;
	uint32 PeakPending = 0;
	uint32 FrontendComponents = 0;
	bool bRecompileRequested = false;
	bool bRecompile = false;
	bool bCollected = false;
	bool bReplayStarted = false;
	bool bReplayOpened = false;
	bool bFinishedThisSession = false;
};
