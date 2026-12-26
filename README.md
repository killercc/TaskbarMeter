# TaskbarMeter

轻量的 Windows 11 x64 性能监控工具。在主屏任务栏左侧用两行显示 CPU、内存、GPU 和显存占用率，以及实时上下行网速。

![TaskbarMeter 双行监控效果示例](docs/preview.png)

## 功能

- **自动避让**  为天气按钮留出空间。任务栏空间不足时先收起显卡数据，仍放不下时暂时隐藏面板。
- **负载提示**  占用率达到 80% 时显示橙色，达到 95% 时显示红色。
- **节省资源**  默认每 2 秒刷新，空闲时降低频率，全屏或锁屏时暂停采样。
- **托盘控制**  单击图标暂停或恢复监控，右键可开启或关闭当前用户的登录自启、重新加载配置或退出。

## 技术栈

使用 C++17 和 Win32 API 创建任务栏子窗口，GDI 绘制界面。通过 Windows 系统 API、性能计数器和 WDDM 采集数据。

## 编译与运行

安装 Visual Studio 的“使用 C++ 的桌面开发”工作负载和 CMake 3.21+，在项目目录执行以下命令。

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
.\build\Release\TaskbarMeter.exe /show
```

如需调整位置、刷新间隔或显示模式，将 [TaskbarMeter.ini](TaskbarMeter.ini) 复制到程序所在目录，修改后从托盘菜单选择“重新加载配置”。
