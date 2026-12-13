# DivaPVSeek

[English](README.en.md) · 简体中文

《初音未来 Project DIVA Mega Mix+》（PC 1.03）DivaModLoader 插件：在 **PV 鉴赏** 中快速倒退/快进、回到开头，或通过底部时间轴点击跳转。

[演示视频](https://www.bilibili.com/video/BV1KpCuzhECN/)

![DivaPVSeek 底部时间轴暂停选点实机截图](docs/images/pv-seek-timeline.jpg)

## 安装方法

1. 在 [Releases](https://github.com/HYDlink/DivaPVSeek/releases) 下载最新 `DivaPVSeek-v*.zip`。
2. 解压得到 `DivaPVSeek` 文件夹，放入游戏根目录的 `mods/` 下（确保路径为 `mods/DivaPVSeek/DivaPVSeek.dll`）。
3. 在 DivaModLoader 管理器（或 `config.toml`）中启用 `DivaPVSeek`。

**从旧版升级**时请先退出游戏。若要保留个人快捷键和界面设置，只需将压缩包里的 `DivaPVSeek.dll` 和 `config.toml` 覆盖到 `mods/DivaPVSeek/`，保留原有的 `settings.ini`。

## 使用方式

进入 **PV 鉴赏** 播放 PV 时使用以下默认快捷键（仅游戏窗口在前台时生效）：

| 快捷键 | 功能 |
| --- | --- |
| `Ctrl + ←` | 跳到上一个章节安全点（起点后 2 秒内再按会跳到更前一个） |
| `Ctrl + →` | 跳到下一个章节安全点 |
| `Ctrl + Home` | 回到 PV 开头 |
| `Ctrl + Shift + ←` / `→` | 向后 / 向前跳转至少 10 秒 |
| `Ctrl + ↑` / `↓` | 手动显示 / 收起底部时间轴 |

### 暂停时选点
- **鼠标悬浮唤醒**：暂停后无需按键，将鼠标移至屏幕底部时间轴区域即可自动唤出时间轴，直接点击或拖动选点；鼠标移开后短暂延迟自动隐藏。
- **键盘选点**：在暂停中按跳转键会在时间轴上移动粉色目标标记并固定显示。
- 选择 **继续播放** 后会自动跳转到目标位置；将目标移回当前位置即可取消。

### 播放中直接点击
- 按 `Ctrl + ↑` 展开底部时间轴后，可直接用鼠标点击刻度跳转。

## 常见设置（`settings.ini`）

配置文件位于 `mods/DivaPVSeek/settings.ini`，可根据需要用记事本修改：
- `[keys]`：自定义各项功能的快捷键。
- `language`：界面语言（`auto` 跟随游戏，或设为 `zh-CN` / `en` / `ja`）。
- `theme`：界面主题（`pearl` 或 `classic`）。
- `overlay`：设为 `0` 可关闭底部提示条与时间轴。

## 注意事项

- 3D PV 支持按切场与动作安全点跳转，包括使用 Edit 动作的曲目（如 PV424）。跳转后会同步角色动作、镜头和独立道具动画（如 PV045《Dear》的吉他）。
- 纯 2D 视频 PV（无 3D 角色动作，如 `PV265`）因游戏原生重置机制会重载视频流，为避免黑屏与音画错位，目前仅保留回到开头（`0:00.0`）。
- 遇到问题请附上 `mods/DivaPVSeek/DivaPVSeek.log` 反馈。
