# MouseHome

**一款轻量、原生的 Windows 鼠标自动归位工具。**

快速、自然地来回晃动鼠标，MouseHome 就会识别这段动作，将光标移动到当前显示器的中心位置，短暂稳定光标后，再把控制权交还给用户。

无需窗口、无需托盘图标，也不需要按快捷键触发。

## 下载

**当前版本：MouseHome v0.5.1（Windows x64）**

[点击这里下载最新 Windows 版本](https://github.com/flywindto/MouseHome/actions/workflows/build.yml)

打开最新一次成功的构建记录，在页面底部的 **Artifacts（构建产物）** 区域下载 **MouseHome-Windows-x64**。解压后，将 `MouseHome.exe` 和 `MouseHome.ini` 放在同一个文件夹中。

> GitHub Actions 的构建产物是临时下载文件，可能会过期。项目暂未发布永久版本的 Release。

## 工作原理

1. 用户在短时间内自然地来回移动鼠标。
2. MouseHome 独立记录 X 坐标和 Y 坐标的变化，不再寻找椭圆长轴，也不再使用 PCA。
3. X 轴检测器只观察 X 坐标，Y 轴检测器只观察 Y 坐标。两者分别识别坐标是否在短时间内连续往返。
4. 任意一个坐标轴达到设定的完整往返次数、回摆幅度和总路径长度，光标就会回到当前显示器中心。

一个完整往返指：沿某一方向移动、反向移动、再回到原来的运动方向。每次反向都必须达到设定的最小回摆距离。

因此，用户不需要画出规整的椭圆或直线。横向、纵向、斜向和不规则轨迹都可以识别，只要 X 或 Y 任意一个方向呈现足够明显的连续往返即可。

光标短暂锁定期间，鼠标点击和滚轮仍然可以正常使用。

**紧急退出快捷键：** `Ctrl + Alt + F12`

## 配置说明

MouseHome 从 `MouseHome.exe` 所在文件夹读取 `MouseHome.ini`。

- 下载包中包含默认配置文件；如果文件不存在，程序会在首次启动时自动创建。
- 可以使用记事本打开配置文件，修改参数并保存，然后重新启动 MouseHome。
- 修改参数不需要重新编译程序。
- 缺失、无效或超出允许范围的数值会自动回退到程序内置默认值。
- 配置文件只在程序启动时读取；修改后必须完全退出并重新启动 MouseHome。

| 参数 | 默认值 | 允许范围 | 说明 |
| --- | ---: | ---: | --- |
| `GestureWindowMs` | 1000 | 100–10000 | 手势识别时间窗口，单位：毫秒 |
| `MinCycles` | 2 | 1–10 | X 或 Y 任意一轴必须完成的完整往返次数 |
| `MinTotalPathPixels` | 160 | 20–5000 | 手势期间累计移动路径的最小长度，单位：像素 |
| `MinVectorPixels` | 5 | 1–100 | 两次有效采样之间至少移动的距离，单位：像素 |
| `MinAxisSwingPixels` | 30 | 10–300 | 单个坐标轴上一次有效回摆的最小距离，单位：像素 |
| `LockDurationMs` | 1000 | 100–10000 | 光标归位后暂时锁定移动的时长，单位：毫秒 |

**降低误触发：** 增大 `MinCycles`、`MinAxisSwingPixels` 或 `MinTotalPathPixels`，都能让触发条件更严格。建议先调整 `MinCycles`，一次增加一轮完整往返。

**从 v0.5.0 升级：** 旧参数 `MinReversals`、`MinSwingPixels` 和 `MinPathPixels` 不再使用。新版本读取 `MinCycles`、`MinAxisSwingPixels` 和 `MinTotalPathPixels`；旧配置文件如果没有这些新参数，会采用新版本内置默认值。建议使用随 v0.5.1 下载包提供的新版 `MouseHome.ini`。

## 从源码构建

MouseHome 使用 C 语言和 Windows API 编写，没有第三方运行时依赖。

项目通过 GitHub Actions 自动编译 Windows x64 版本。向 `main` 分支推送代码后，构建工作流会自动运行。普通用户无需安装 Visual Studio，直接下载构建产物即可使用。

## 安全与兼容性说明

- 程序尚未进行代码签名，Windows SmartScreen 可能显示安全提示。
- MouseHome 使用 Windows 底层鼠标钩子，仅在归位和短暂锁定期间拦截鼠标移动。
- 程序运行期间可以随时使用紧急退出快捷键。

## 项目状态

MouseHome 是一个轻量的个人工具，目前以公开源码和 Windows x64 构建产物的形式分享。

**当前开发版本：v0.5.1**

## 许可协议

目前项目尚未添加开源许可协议。仓库公开可见，并不自动代表他人可以自由复制、分发或发布修改版本。作者可在之后选择并添加合适的许可协议。
