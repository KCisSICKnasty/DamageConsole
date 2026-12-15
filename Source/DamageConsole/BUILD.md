# 实测伤害明细｜直接读取游戏结算数据

## DamageConsole 0.1.8 构建说明

发布目标为 Windows x64、Fallout 4 1.10.163.0、F4SE 0.6.23。将 Source/DamageConsole 解压到单独的可写目录。不要在 MO2 已启用的模组目录里构建。

## 本机准备

1. 安装 Visual Studio 的 MSVC x64 C++ 工具、Windows SDK 和 .NET Framework 4.x。打开 x64 Native Tools Command Prompt，进入包含 build.cmd 的目录。
2. 准备 F4SE 0.6.23 的源码与对应 common 源码。第一个参数指向同时包含 common/IPrefix.h、f4se/f4se/GameAPI.cpp 和 f4se/f4se_common/Relocation.cpp 的目录。
3. 准备 Fallout 4 Creation Kit 的 Papyrus Compiler 目录，保留 PCompiler.dll、PapyrusAssembler.exe 及原有依赖。第二个参数指向该目录。第三个参数指向含 Institute_Papyrus_Flags.flg 的脚本源目录。SDK、编译器和官方标志文件由开发者自行提供。

## 编译

以下路径仅作示例，替换为本机实际目录。工作路径不要含分号。

```bat
build.cmd "D:\SDK\F4SE\src" "D:\Fallout 4\Papyrus Compiler" "D:\Fallout 4\Data\Scripts\Source\Base"
```

构建将编译 DamageConsole.cpp，使用 Compile.cs 调用 Papyrus 编译器，再将 DamageConsole.psc 生成的汇编交给 PapyrusAssembler。成功后 dist 下包含 F4SE/Plugins/DamageConsole.dll 和 Scripts/DamageConsole.pex。脚本不会安装文件或启动游戏。

## 修改注意

所有原生地址和字段布局均绑定 1.10.163.0。移植时必须重新核对调用约定、数据结构和转交路径。不要只改版本检查。修改脚本函数时同步修改 C++ 原生注册和 Papyrus 声明。
