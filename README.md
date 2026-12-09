# 案上 Anshang

案上是一款透明的桌面待办工具，适用于 Windows 10 和 11（x64）。从 GitHub Releases 下载 `Anshang-Windows-x64.zip`。将 ZIP 解压到可写的文件夹，双击 `Anshang.exe` 即可运行。任务、位置和设置保存在 `data/anshang.db`。 [下载便携版](https://github.com/chaeoi/anshang/releases/latest/download/Anshang-Windows-x64.zip)

![案上的透明桌面界面](https://raw.githubusercontent.com/chaeoi/anshang/main/docs/preview.png)

## 操作

- 点右上角「新建待办」，或在窗口有焦点时按 `Ctrl+N`。
- 点方框完成事项。完成项打勾、加删除线，并移到清单底部。再次点勾即可取消完成。
- 点完成项右侧的垃圾桶可将它移入回收站。右键托盘图标，打开「设置 → 回收站」，可恢复、永久删除或清空。
- 拖动「案上」标题可移动窗口。右键单击 Windows 任务栏通知区域内的案上图标，选择「锁定」或「解锁」。锁定后鼠标点击穿透主窗口，解锁后可继续操作。图标也可能收在通知区域的上箭头菜单中。
- 托盘菜单可临时显示窗口、置顶、打开设置或退出。悬停显示和重置位置在设置的「桌面」页。
- 开启悬停显示后，鼠标移入窗口原来的区域即可显示，移出后自动隐藏。关闭置顶时，鼠标移到露出的桌面区域可以唤出窗口。
- 列表较长时，将鼠标移到控件上滚动，或在窗口有焦点时按 `Page Up`、`Page Down`。

## 字体与数据

打开「设置 → 外观」可选 Windows 已安装的字体、切换深色文字，并预览实际效果。 [设置界面预览](docs/settings.png)

解压目录包含 `Anshang.exe` 和 `data/`。备份时先退出案上，再复制 `data/`。首次打开新版时，已有的 `data/todo.tsv` 会导入数据库，原文件留在数据目录中。 [数据结构与升级说明](docs/data.md)

## 开发

构建和发布流程见 [构建说明](https://github.com/chaeoi/anshang/blob/main/docs/build.md)。
