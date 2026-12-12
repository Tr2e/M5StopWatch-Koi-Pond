# 锦鲤池 · Koi Pond

**[在线试玩](https://tr2e.com.cn/M5StopWatch-Koi-Pond/tools/koi/design.html)** · **[用 M5Burner 烧录](https://burner.m5stack.com/KQ2ZH8)**

![M5StopWatch 锦鲤池封面，一条红白锦鲤展开双鳍](assets/cover.png)

给 M5Stack StopWatch 圆屏做的互动锦鲤池。轻点水面，鱼饵落下，两道明暗不同的波纹向外散开。锦鲤转身游近，张嘴吸走鱼饵，浮叶也跟着水波轻轻起伏。

画面由像素块和字符组成。静水保持纯黑，只有锦鲤、浮叶、鱼饵和涟漪带一点辉光。

## 先试一试

- **浏览器试玩**　打开[在线锦鲤池](https://tr2e.com.cn/M5StopWatch-Koi-Pond/tools/koi/design.html)，轻点水面指定投饵位置，或按「投饵」随机投下一粒鱼饵。下载源码后也可以直接打开 `tools/koi/design.html` 离线试玩。
- **手表烧录**　用 USB 连接 M5Stack StopWatch，打开 [M5Burner 固件页](https://burner.m5stack.com/KQ2ZH8)，点击「Burn to device」按提示烧录，无需自行编译。烧录前请备份需要保留的数据。

## 构建与烧录

硬件为 M5Stack StopWatch（ESP32-S3，16 MB Flash，八线 PSRAM）。使用 Git、Python 3 和已激活的 ESP-IDF 5.5.4 环境。在项目根目录运行以下命令。

```sh
python3 fetch_repos.py
idf.py build
```

首次构建需要联网。脚本按 [repos.json](repos.json) 中的版本下载 M5GFX、M5IOE1 和 M5PM1，并应用 I²C 兼容补丁。ESP-IDF 组件管理器负责其余依赖。项目已指定 ESP32-S3 目标。

这是独立固件，烧录会替换手表当前运行的程序。先备份需要保留的数据，再连接 USB 并运行以下命令。连接多台设备时，用 `idf.py -p PORT flash` 选择串口。

```sh
idf.py flash
```

`build/StopWatch-Koi.bin` 是应用镜像。首次烧录请使用上面的命令一同写入引导程序和分区表。

## 代码导览

| 位置 | 功能 |
| --- | --- |
| [main/main.cpp](main/main.cpp) | 读取触摸事件，以 60 Hz 更新鱼的运动，目标显示频率为 30 Hz |
| [main/koi_board.cpp](main/koi_board.cpp) | 初始化屏幕、电源、触摸，传输居中的 466 × 466 画面 |
| [main/koi/koi_fish.cpp](main/koi/koi_fish.cpp) | 控制游动、转向、摆尾和进食 |
| [main/koi/koi_water.cpp](main/koi/koi_water.cpp) | 模拟浮叶、鱼饵和落水波纹 |
| [main/koi/koi_pond.cpp](main/koi/koi_pond.cpp) | 将场景合成到 66 × 46 的字符网格，绘制辉光和 RGB565 帧 |

## 在电脑上测试

安装支持 C++17 的编译器后，可以直接测试固件使用的渲染与行为代码，无需连接手表。

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Imain/koi main/koi/koi_*.cpp tools/koi/check.cpp -o koi-check
./koi-check
```

测试覆盖连续投饵、水波扩散与淡出、长时间运行的计时精度、圆屏裁剪和帧缓冲边界。运行 `./koi-check pond.ppm ripple` 可导出一张初始画面和四张投饵后的画面。

## 许可

项目采用 [MIT 许可证](LICENSE)。第三方依赖遵循各自的许可证。
