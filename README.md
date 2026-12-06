# LyraShaderWarmup 使用说明

适用于 LyraStarter 的 **UE 5.8 / Win64 Development / DirectX 12（SM6）** 交付包。插件会收集主菜单场景组件的渲染管线状态对象（PSO），并等待引擎处理已排队的预编译任务。进入其他地图后，仍可能遇到此前未处理过的 PSO。

## 首次启动

1. 保持交付包的完整目录结构，从 `Windows` 目录双击 `LyraGame.exe`。
2. 看到“着色器编译中”和进度条后等待，完成后会自动进入主菜单。
3. 预热完成后，插件将结果写入游戏 `Saved` 目录下的 `ShaderWarmup.txt`。构建、图形 API、显卡和驱动等信息与上次记录匹配时，后续普通启动会跳过首次预热。

## 手动重新编译

1. 在主菜单打开 **选项 → 视频**，滚动到 **图像质量**。
2. 找到 **重新编译着色器**，点击右侧的 **重新编译**。
3. Windows 打包版会自动重启。等待预热完成，游戏会返回主菜单。

在编辑器 PIE 中，点击后会重新加载主菜单地图。PIE 可验证按钮、进度界面和页面切换，实际 PSO 编译请以 DX12 打包版为准。

## 从工程重新打包

项目已在 `LyraStarter.uproject` 启用 `LyraShaderWarmup`。`Config/Windows/WindowsEngine.ini` 启用了 PSO 预热和用户管线缓存。`Config/DefaultGame.ini` 保留 `bUseIoStore=True` 和 `bGenerateNoChunks=True`，使本交付包的项目着色器库随主容器加载。

从工程根目录运行以下 PowerShell 命令。将 `$LyraEngine` 改为本机的 UE 5.8 安装目录。示例使用与交付测试一致的 DX12 SM6 配置，输出到工程 `Saved/ShaderWarmupWin64/Package`。

```powershell
$LyraEngine = 'E:\UE_5.8'
$LyraProject = (Resolve-Path .\LyraStarter.uproject).Path
$PackageRoot = Join-Path (Split-Path -Parent $LyraProject) 'Saved\ShaderWarmupWin64'
$CookOutput = Join-Path $PackageRoot 'Cook\Windows'
$StageOutput = Join-Path $PackageRoot 'Stage'
$PackageOutput = Join-Path $PackageRoot 'Package'

& "$LyraEngine\Engine\Build\BatchFiles\Build.bat" LyraGame Win64 Development "-Project=$LyraProject" -WaitMutex
if ($LASTEXITCODE -ne 0) { throw 'LyraGame build failed.' }

$PackageArgs = @(
    'BuildCookRun', "-project=$LyraProject", '-nop4', '-platform=Win64',
    '-target=LyraGame', '-clientconfig=Development', '-skipbuild',
    '-cook', '-stage', '-pak', '-archive', '-unattended', '-utf8output',
    "-cookoutputdir=$CookOutput", "-stagingdirectory=$StageOutput", "-archivedirectory=$PackageOutput",
    '-ini:Game:[/Script/UnrealEd.ProjectPackagingSettings]:bUseZenStore=false',
    '-ini:Engine:[/Script/WindowsTargetPlatform.WindowsTargetSettings]:-D3D11TargetedShaderFormats=PCD3D_SM5',
    '-ini:Engine:[/Script/WindowsTargetPlatform.WindowsTargetSettings]:-VulkanTargetedShaderFormats=SF_VULKAN_SM6'
)
& "$LyraEngine\Engine\Build\BatchFiles\RunUAT.bat" @PackageArgs
if ($LASTEXITCODE -ne 0) { throw 'LyraGame packaging failed.' }
```

## 验收与排查

| 场景 | 检查方法 |
| --- | --- |
| 复测首次启动 | 在包的 `Windows` 目录运行 `& .\LyraStarter\Binaries\Win64\LyraGame.exe -dx12 -UserDir=ShaderWarmupSmokeTest`。每次复测换一个新的目录名。该示例的日志位于 `Windows/LyraStarter/ShaderWarmupSmokeTest/Saved/Logs/`。 |
| 确认预热完成 | 在 `LyraStarter.log` 或重启后新写入的日志中搜索 `First-run PSO warmup completed` 或 `Manual PSO warmup completed`。手动重编后，交付包的验收日志记录了 `Reopened user cache: yes`。 |
| 主菜单显示默认材质 | 搜索 `Missing shader resource` 或 `Default Material will be used`。检查 `Windows/LyraStarter/Content/Paks/` 中的 `global.utoc`、`global.ucas` 和 `LyraStarter-Windows.pak`、`.utoc`、`.ucas` 是否为同一次打包产物。若重新打包后复现，确认 `bGenerateNoChunks=True` 并重新 Cook、打包。 |
| 日志报告预热超时 | 预热达到 180 秒上限时会返回主菜单，并在 `PSO warmup timed out` 日志中记录剩余任务数。可通过视频设置再次触发预热。 |

交付包已验证首次启动、手动重编和主菜单材质。PIE 已验证启动和手动重编后的主菜单切换，该次 PIE 的 PSO 队列为 0。
