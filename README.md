# DivaPVSeek

《初音未来 Project DIVA Mega Mix+》（PC 1.03）DivaModLoader 插件：在 **PV 鉴赏** 中快速倒退/快进、回到开头，或通过底部时间轴点击跳转。

## 安装方法

1. 在 [Releases](https://github.com/HYDlink/DivaPVSeek/releases) 下载最新 `DivaPVSeek-v*.zip`。
2. 解压得到 `DivaPVSeek` 文件夹，放入游戏根目录的 `mods/` 下（确保路径为 `mods/DivaPVSeek/DivaPVSeek.dll`）。
3. 在 DivaModLoader 管理器（或 `config.toml`）中启用 `DivaPVSeek`。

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
- 在 **暂停中** 按跳转键不会立刻跳转，而是在时间轴上移动粉色目标标记；也可直接用鼠标点击或拖动时间轴选点。
- 选择 **继续播放** 后会自动跳转到目标位置；将目标移回当前位置即可取消。

### 播放中直接点击
- 按 `Ctrl + ↑` 展开底部时间轴后，可直接用鼠标点击刻度跳转。

## 常见设置（`settings.ini`）

配置文件位于 `mods/DivaPVSeek/settings.ini`，可根据需要用记事本修改：
- `[keys]`：自定义各项功能的快捷键。
- `language`：界面语言（`auto` 跟随游戏，或设为 `zh-CN` / `en` / `ja`）。
- `ui_theme`：界面主题（`pearl` 或 `classic`）。
- `overlay`：设为 `0` 可关闭底部提示条与时间轴。

## 注意事项

- 部分全程只有一个连续长动作的 PV（如 `pv_001`）没有中间章节安全点，默认只能回到开头。
- 遇到问题请附上 `mods/DivaPVSeek/DivaPVSeek.log` 反馈。
