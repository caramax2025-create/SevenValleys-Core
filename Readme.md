# SevenValleys Core (开源内核)

基于 [Deskflow](https://github.com/deskflow/deskflow) 的衍生作品，采用 **GPL-2.0-only + OpenSSL Exception** 许可。

本仓库仅包含开源内核部分（GPL），商业 GUI / 账号 / 增值服务属于独立闭源产品，不在本仓库内。

## 许可与合规
- 主许可：`LICENSE`（GPL-2.0-only）
- OpenSSL 例外：`LicenseRef-OpenSSL-Exception.txt`
- Qt 6.9.3：LGPLv3-only，动态链接，未修改源码（`Qt-LGPLv3.txt`）
- 修改清单与源码获取说明：`SOURCE.txt`

## 构建
Windows x64 / MSVC 2022 / Qt 6.9.3，执行 `.\构建.ps1` 即可产出 `SevenValleys-core.exe` / `SevenValleys-daemon.exe`。
详细步骤见 `build.md`。

## 主要修改（相对上游）
- IPC v1 服务端（JSON-Lines + token 鉴权）
- 强制升级门禁能力
- 启动按钮停止状态机兜底修复（2026-12-22）
完整清单见 `SOURCE.txt`。
