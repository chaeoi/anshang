# 案上 Anshang

案上是一款透明的桌面待办工具，适用于 Windows 10 和 11（x64）。从 GitHub Releases 下载 `Anshang-Windows-x64.zip`。将 ZIP 解压到可写的文件夹，双击 `Anshang.exe` 即可运行。任务、位置和设置保存在同目录的 `todo.tsv`。 [下载便携版](https://github.com/chaeoi/anshang/releases/latest/download/Anshang-Windows-x64.zip)

![案上的透明桌面界面](https://raw.githubusercontent.com/chaeoi/anshang/main/docs/preview.png)

## 操作

- 点右上角「新建待办」，或在窗口有焦点时按 `Ctrl+N`。
- 点待办前的方框标为完成。点已完成事项前的垃圾桶，将它移入回收站。
- 在回收站点左侧垃圾桶可永久删除该条，点「全部清除」可清空回收站。右侧的箭头可将事项恢复到「已完成」。
- 拖动「案上」标题可移动窗口。右键单击 Windows 任务栏通知区域内的案上图标，选择「锁定位置」或「解锁位置」。图标也可能收在通知区域的上箭头菜单中。
- 置顶、悬停显示、深色文字和退出可在托盘右键菜单中操作。托盘菜单还可以临时显示窗口、重置位置或打开字体文件夹。
- 开启悬停显示后，鼠标移入窗口原来的区域即可显示，移出后自动隐藏。关闭置顶时，鼠标移到露出的桌面区域可以唤出窗口。
- 列表较长时，将鼠标移到控件上滚动，或在窗口有焦点时按 `Page Up`、`Page Down`。

## 更换字体

默认字体为随软件附带的霞鹜文楷（LXGW WenKai Regular）。退出软件，将字体放入软件目录中的 `fonts` 文件夹。TTF 文件命名为 `custom.ttf`，OTF 文件命名为 `custom.otf`。重启后生效。两个文件同时存在时优先使用 `custom.ttf`。移除自定义字体并重启即可恢复默认。

默认字体的许可证附在 `fonts/OFL.txt`。 [霞鹜文楷项目](https://github.com/lxgw/LxgwWenKai)

## 开发

构建和发布流程见 [构建说明](https://github.com/chaeoi/anshang/blob/main/docs/build.md)。
