<p align="center">
  <img src="design/screenshots/banner.png" alt="VI:MP 社区多人模式" width="820">
</p>

# VI-MP-CN · 简体中文客户端

[下载 Windows x64 汉化版](https://github.com/shisan98/VI-MP-CN/releases/tag/cn-0.4.0-beta.3) · [上游项目](https://github.com/VI-MP/VI-MP) · [官网](https://vimp.app) · [文档](docs/)

VI:MP 是 GTA VI 的社区多人模式，支持专用服务器、文字和语音聊天，以及采用 FiveM 模式的 Lua 资源。VI-MP-CN 跟随上游稳定版，提供简体中文启动器和游戏内界面，保留原版 VI:MP 标识。

当前源码基于 [VI:MP v0.4.0-beta.3](docs/releases/v0.4.0-beta.3.md)。这是 Windows x64 汉化预发行版，仅供测试。自由城专属组件尚未在公开环境启用，该服务器暂不开放连接。

> **先备份存档。** 项目仍处于实验阶段。请自备游戏和运行环境。下载包不含游戏文件、存档或开服程序。

## 下载与连接

1. 准备 64 位 Windows 10 或 11、Microsoft Edge WebView2 运行时，以及 GTA VI Xbox Series 版 1.0.2.1。支持 larp 及其分支（如 Vodka）、VIctory 及其分支和 Darner。不同运行环境的兼容程度见[运行环境说明](docs/RUNTIMES.md)。
2. 在 [Releases](https://github.com/shisan98/VI-MP-CN/releases) 的 **Assets** 中下载 `VI-MP-CN-v0.4.0-beta.3-windows-x64.zip`。GitHub 自动生成的 **Source code** 是源码，不能直接运行。
3. 将 ZIP 完整解压到独立目录。保留 `loader` 子目录和 `client.sha256`，双击 `vimp.exe`。首次设置时选择运行程序和玩家名，必要时指定 `game_scarlett_master.exe`。
4. 请保留随包提供的 config.ini，默认使用简体中文。若界面为英文，打开 **Settings → Language**，选择 **简体中文** 并保存。
5. 在服务器列表选择服务器，或输入 `地址:端口` 直接连接。默认端口为 `7788`。请使用支持此版本的服务器。

**记住密码**　连接需要密码的服务器时可勾选「记住密码」。密码按服务器地址和端口保存在本机当前用户的 Windows 凭据管理器中。下次留空即可连接，取消勾选可删除记录。请勿在共享电脑上勾选。

**保留汉化**　在「设置 → 更新」选择测试版（Beta）并保存，点击「立即检查」。本包默认先通知，仅从本仓库更新汉化客户端。旧版 0.3.9 若提示组件缺失，请将本包完整解压到新目录，保留原目录。

**核对下载**　在下载目录运行以下命令，将输出与对应 Release 公布的 SHA-256 逐位比较。

```powershell
Get-FileHash .\VI-MP-CN-v0.4.0-beta.3-windows-x64.zip -Algorithm SHA256
```

### 游戏内快捷键

| 按键 | 用途 |
| --- | --- |
| F2 | 界面、聊天和语音设置 |
| F3 | 显示或隐藏玩家列表 |
| T | 打开聊天，Enter 发送，Esc 取消 |
| N | 按住说话，可在 F2 设置常开麦克风 |
| G | 以乘客身份上车 |
| F11 | 显示调试面板，需先在 F2 启用 |
| `/help` | 查看当前服务器的聊天命令 |

启动器连接前会检查并安装客户端插件。游戏结束后会清理临时安装的插件，保留 `vimp.ini`。可参考[设置示例](client/vimp.ini.example)。如果连接前提示文件缺失或校验失败，请关闭游戏，重新完整解压同一个发行包，避免混用不同版本的文件。

### 界面预览

以下为上游原版截图，供了解界面布局。

![启动器中的服务器列表和连接面板](design/screenshots/launcher.png)

![游戏内玩家名牌、玩家列表与左下角连接状态](design/screenshots/ingame.png)

### 命令行连接

在解压目录打开 PowerShell。将路径、昵称和示例地址换成自己的值。

```powershell
.\vimp.exe config larp C:\larp
.\vimp.exe config name Player
.\vimp.exe servers add Home 192.168.1.10
.\vimp.exe servers
.\vimp.exe play Home
```

`vimp.exe help` 列出完整命令。`--save` 从已有存档进入自由模式，`--story` 按原存档进入剧情。更多信息见[上游 v0.4.0-beta.3 使用说明](https://github.com/VI-MP/VI-MP/blob/v0.4.0-beta.3/README.md)。

## 联机与开服

客户端插件负责游戏内同步和界面。专用服务器管理玩家、可见范围和 Lua 资源。支持 `fxmanifest.lua`、客户端和服务端脚本、事件、导出及状态包，具体范围见 [FiveM 兼容性清单](docs/FIVEM-COMPAT.md)。

本仓库的客户端压缩包用于加入服务器。要使用启动器里的开服功能，请另取[上游 v0.4.0-beta.3 完整发行包](https://github.com/VI-MP/VI-MP/releases/tag/v0.4.0-beta.3) 或从源码构建。使用完整包时，可在启动器配置服务器，也可在完整包目录运行：

```powershell
.\vimp-server.exe --bind 0.0.0.0:7788 --name "My server" --cfg server\server.cfg
```

- **服务器配置**　参考 [server.cfg 示例](packaging/server.cfg.example)。对外开放前检查 TCP 和 UDP 端口、访问权限与公开列表设置。
- **资源管理**　通过 `start`、`stop`、`restart`、`ensure` 和 `refresh` 管理资源。参阅 [Lua 资源](docs/RESOURCES.md)、[网页界面](docs/NUI.md) 和[语音](docs/VOICE.md)。
- **管理权限**　用 ACE 控制踢出、封禁等命令。仅向可信管理员授权。服务器的 `resources.key` 应妥善备份并保密，不要随客户端分发。请勿公开上传配置、封禁记录、存档或未经脱敏的日志。

## 从源码构建

安装 Rust、Visual Studio 2022 C++ 构建工具和 CMake。在仓库根目录运行以下命令。请按上游说明准备 libopus、V8 和 .NET。

```powershell

powershell -ExecutionPolicy Bypass -File tools\fetch-opus.ps1
.\tools\build.cmd
```

启动器和服务端输出到 `target\release`，插件输出到 `build\client\Release`。本机测试可使用 `vimp-bot` 模拟玩家。修改翻译后，在安装 Node.js 的环境运行 `node tools/i18n-check.mjs`，检查缺失键、变量和标签。

| 目录 | 内容 |
| --- | --- |
| [launcher/locales](launcher/locales/) | 启动器语言包，中文文件为 `zh-CN.json` |
| [client](client/) | 游戏插件、界面、字体和游戏内翻译 |
| [cli](cli/) | 窗口、命令行、连接与更新 |
| [server](server/) | Rust 专用服务器与 Lua 资源 |
| [proto](proto/) | 客户端与服务器共用的[网络协议](docs/PROTOCOL.md) |
| [bot](bot/) | 联机测试工具 |

## 反馈与许可

翻译问题请在[汉化仓库 Issues](https://github.com/shisan98/VI-MP-CN/issues) 提交版本号、原文和建议译文。截图请遮挡个人信息。安全问题请按[安全说明](docs/SECURITY.md) 私下报告。上游社区可通过 [Discord](https://discord.gg/PAAVfqVw6M) 或 [Fluxer](https://fluxer.gg/d1mOVKb1) 交流。

本项目遵循 [GPL-3.0-or-later](LICENSE)。第三方代码、字体和许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。感谢上游 VI:MP 项目及所有贡献者。

本项目由社区独立维护，与 Rockstar Games 和 Take-Two Interactive 无隶属或授权关系。Grand Theft Auto 和 Rockstar Games 商标归各自权利人所有。
