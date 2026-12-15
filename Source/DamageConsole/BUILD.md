CommonLibF4 · 0.1.8 · Fallout 4 1.10.163.0



使用带 C++23 支持的 MSVC x64、Windows SDK、xmake 3.x 和 PowerShell 7.4 或更新版。首次配置需要下载依赖。克隆 commonlibf4 分支后，在仓库根目录初始化固定版本的子模块。

    git submodule update --init --recursive

设置环境变量 F4SE_SRC，指向 F4SE 0.6.23 源码的 src 目录（含 common 和 f4se 子目录）。

使用 .NET Framework 4.x 和 Creation Kit 编译脚本。设置 PAPYRUS_COMPILER 指向包含 PCompiler.dll 和 PapyrusAssembler.exe 的目录。PAPYRUS_IMPORTS 为分号分隔的脚本导入目录，需包含 Institute_Papyrus_Flags.flg。

运行以下命令。构建脚本只写入本工程，在 Packages 生成带配置和说明的 ZIP。

    pwsh -File ./build.ps1

依赖许可及例外条款见 vendor/commonlibf4 及其 lib/commonlib-shared 目录中的 LICENSE、EXCEPTIONS。构建包附带这些文件。源码见 https://github.com/Luguode-Rogue/DamageConsole/tree/commonlibf4 。
