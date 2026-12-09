# 案上 Anshang

案上是一款透明的桌面待办工具，适用于 Windows 10 和 11（x64）。从 GitHub Releases 下载 `Anshang-Windows-x64.zip`。将 ZIP 解压到可写的文件夹，双击 `Anshang.exe` 即可运行。任务、位置和设置保存在 `data/anshang.db`。 [下载便携版](https://github.com/chaeoi/anshang/releases/latest/download/Anshang-Windows-x64.zip)

![案上的透明桌面界面](https://raw.githubusercontent.com/chaeoi/anshang/main/docs/preview.png)

## 操作

- 点右上角「新建待办」。可以选填截止日期，点「添加」保存。
- 点方框完成事项。完成项打勾、加删除线，并移到清单底部。桌面默认显示前 15 条，超出时显示省略号。
- 右键托盘图标，选择「打开案上」。在「待办」页查看全部事项和完整文字，点行尾灰色垃圾桶移入回收站。
- 在「回收站」页，点恢复图标可让事项回到原状态，点红色垃圾桶可永久删除单条事项。也可以清空回收站。
- 拖动「案上」标题可移动窗口。右键单击 Windows 任务栏通知区域内的案上图标，选择「锁定」或「解锁」。锁定后鼠标点击穿透主窗口，解锁后可继续操作。图标也可能收在通知区域的上箭头菜单中。
- 从托盘菜单可置顶或退出。悬停显示和重置位置在「设置」页的「桌面行为」区域。
- 开启悬停显示后，鼠标移入窗口原来的区域即可显示，移出后自动隐藏。关闭置顶时，鼠标移到露出的桌面区域可以唤出窗口。

## 字体与数据

在「设置」页可选择 Windows 已安装的字体，调整桌面面板的宽度、高度、显示条数和字号，也可切换桌面截止日期和文字颜色。界面字体应用到案上所有页面，桌面字号只调整面板。 [设置界面预览](docs/settings.png)

解压目录包含 `Anshang.exe` 和 `data/`。备份时先退出案上，再复制 `data/`。首次打开新版时，已有的 `data/todo.tsv` 会导入数据库，原文件留在数据目录中。 [数据结构与升级说明](docs/data.md)

## 开发

构建和发布流程见 [构建说明](https://github.com/chaeoi/anshang/blob/main/docs/build.md)。
