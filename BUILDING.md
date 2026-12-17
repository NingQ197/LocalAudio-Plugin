# 从源码构建

同一套工具可以生成音频版（`audio`）和屏幕版（`screen`）。插件与安装器的显示版本来自 CMake 的 LA_RELEASE_VERSION；安装器固定数值版本来自 CMake 项目版本。此分支构建 2.5.6-preview.1。

## 工具和依赖

- Windows x64、CPython 3.12（64 位）、CMake 3.20+、Ninja。
- 主插件使用 LLVM-MinGW x64 UCRT C++17 工具链。
- 原生界面桥使用 MSVC x64 和 **Qt 5.15.2 MSVC ABI**，与 TS 3.6.2 的 Qt 运行库匹配。
- 独立安装包使用 NSIS 3.13，需要用户已有官方 TeamSpeak 3.6.2（64 位）。

将 `<Python312>` 替换为 CPython 3.12（64 位）的安装目录：

```powershell
& "<Python312>\python.exe" -m venv .venv
.\.venv\Scripts\python.exe -m pip install --require-hashes --only-binary=:all: -r requirements-build.txt
.\.venv\Scripts\python.exe tools/fetch_dependencies.py
```

构建依赖锁定为 CPython 3.12 / Windows x64 的固定 wheel 版本和 SHA256；pip 会拒绝不匹配的载荷。后续 Python 构建命令均显式使用此虚拟环境，无需更改 PowerShell 执行策略。

下载脚本校验固定版本依赖的 SHA256，包括 RNNoise v0.2、模型数据、nlohmann/json 3.12.0、WebView2 SDK、Sherpa-ONNX 2.0.1、GTCRN 模型与 DPDFNet 模型。`third_party/ts3sdk` 提供插件 API 26 声明；`third_party/sherpa/c-api.h` 提供动态加载声明。

## 1. 编译原生 Qt 界面桥

在 MSVC x64 开发命令行中，设置 Qt 开发目录：

```powershell
cmake -S native-ui -B build/native-ui -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=<Qt-5.15.2-msvc2019_64>
cmake --build build/native-ui --config Release
Copy-Item build/native-ui/Release/ningq_denoise_ui.dll deps/runtime/
```

界面桥动态使用客户端已有的 Qt 库，安装器不携带 Qt DLL。

## 2. 生成资源清单

```powershell
.\.venv\Scripts\python.exe tools/prepare_resources.py audio --runtime deps/runtime --output build/bundle-audio --encrypt
```

屏幕版将 `audio` 换为 `screen`。省略 `--encrypt` 可生成可读界面资源。每次使用新的输出目录；加密构建会生成独立资源密钥，生成的头文件只供本次 DLL 编译使用，不应提交至仓库。

## 3. 编译插件

将 LLVM-MinGW 的 `clang` / `clang++` 加入 PATH 后执行：

```powershell
cmake -S . -B build/audio -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DLA_EDITION=audio -DLA_RESOURCE_BUNDLE=<absolute-bundle-audio-path>
cmake --build build/audio
```

输出为 `build/audio/ts3localaudio.dll` 和 `build/audio/client-check.exe`。屏幕版使用 `-DLA_EDITION=screen`，并指定对应资源目录与构建目录。

## 4. 构建独立安装器

从 [NSIS 官方下载页](https://nsis.sourceforge.io/Download) 获取 `nsis-3.13.zip`，校验 SHA256 后解压：

```powershell
if ((Get-FileHash .\nsis-3.13.zip -Algorithm SHA256).Hash -ne 'BA63DFFC4410EE89193E1CB5A41989991BD77C61068DA17E3156D136B7B0B3D8') { throw 'NSIS archive hash mismatch' }
```

安装器构建脚本要求 NSIS 3.13 或更新版本；升级工具链时应核对上游发布信息和包哈希。Linux 上可用已验证的原生 NSIS 3.13+ 交叉打包同一脚本；这不代替 Windows 原生安装验证。

从微软官方渠道取得 x64 WebView2 与 VC++ 离线安装程序。脚本中的 SHA256 固定依赖版本；升级依赖时应同步更新哈希。

```powershell
.\.venv\Scripts\python.exe tools/build_installer.py --edition audio --bundle build/bundle-audio --dll build/audio/ts3localaudio.dll --helper build/audio/client-check.exe --webview-installer <official-WebView2-offline.exe> --vc-installer <official-vc_redist.x64.exe> --makensis <NSIS-3.13-makensis.exe> --output <LocalAudio-Audio.exe>
```

安装器要求 Windows 10 21H2（19044）及更新的 64 位系统。该门槛只表示允许安装，不保证每个系统补丁版本都能按应用采集；预览版的 Windows 原生兼容性仍待验证。DLL 与资源目录必须成套部署；资源目录中的 `release-info.json` 记录本次构建文件的哈希。

打包前会校验资源清单中的版本和 edition，以及 UI、降噪运行库、许可和 Loader 的文件集合与哈希。音频版拒绝屏幕版资源或多余文件；明文和加密 UI 不能混用。升级清理清单仍保留旧屏幕资源路径，便于从屏幕版切换到音频版。

可独立运行打包边界回归检查：

```powershell
python -m unittest discover -s tests -p 'test_*.py' -v
```
