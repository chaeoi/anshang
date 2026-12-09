# 构建与发布

在 Linux 上用 Bash、Python 3 和 x64 MinGW-w64 构建 Windows 便携版。Ubuntu 可安装 `g++-mingw-w64-x86-64-posix` 获得交叉编译工具链。 首次构建会从 SQLite 官网下载固定版本的源码并校验哈希。

```bash
bash scripts/build.sh
python3 scripts/package.py
(cd dist && sha256sum --check SHA256SUMS)
```

可直接运行的 Windows 目录在 `build/Anshang/`。打包脚本只将 EXE 和空的 `data/` 目录写入 `dist/Anshang-Windows-x64.zip`。

| 路径 | 用途 |
| --- | --- |
| `src/` | C++ 源码 |
| `assets/` | 图标和 Windows 资源 |
| `scripts/` | 本地构建和打包 |
| `.github/` | 发布工作流和版本脚本 |

## 版本号

GitHub Actions 在推送 `main` 后用提交时间的 UTC 年月分配版本。标签格式是 `年.月.当月序号`，当月从 `1` 开始，重跑时沿用同一提交的标签。发布工作流会把同一个版本写入 EXE 文件属性和 GitHub Release，并附上 ZIP 的 SHA-256 校验文件。

本地构建读取当前提交上的发布标签，开发提交用 `0.0.0`。也可运行 `bash scripts/build.sh 2026.12.1` 指定构建版本。

发布任务按队列执行。一批提交推送时，工作流为该次推送的最后一个提交编号。构建失败后可重跑原任务，保留已经分配的编号。旧版本补发时，`latest` 始终指向已公开的最高版本。
