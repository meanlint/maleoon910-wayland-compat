# maleoon910-wayland-compat

适用于 **麒麟 9000C（Maleoon 910 GPU + `hisi-dpu-drm`）** 的开源 Wayland / EGL / GBM / GLES 兼容层与零拷贝协议转换器，让现代 Linux 发行版（如 Fedora 42–45、Debian、Ubuntu、Arch Linux ARM）上的 **KDE Plasma 6 (Wayland)**、**Plasma Login Manager**、**Qt6** 与 **GTK4** 能够直接使用 Maleoon 910 硬件加速，并确保 **Xwayland / X11 应用**无花屏稳定显示，且**不覆盖系统任何 Mesa / GLVND 文件**。

> **免责声明 / Legal Notice**
> - 本项目为非官方独立开源互操作兼容层（MIT License），与华为技术有限公司及麒麟软件有限公司无任何关联。
> - **本仓库不包含任何华为或麒麟专有闭源驱动、编译器或固件二进制文件。**
> - 用户需使用本项目提供的 `scripts/extract-blobs.sh`，从自己合法拥有的擎云电脑原厂预装系统（Kylin V10 / UOS）中本地提取所需的闭源库与固件。

---

## 工作原理

华为 Maleoon 910 的原厂闭源用户态驱动（`libGFX_hisi.so.0.8.0` / `libhvgr.so`）最初面向旧版 Wayland/UKUI 环境构建，在现代 Linux 发行版与 KDE Plasma 6 上存在 5 个核心障碍，本项目通过 6 个轻量级 C 垫片逐一解决：

1. **私有 Wayland 缓冲协议桥接（`src/maleoon_wl_bridge.c`）**
   - 驱动客户端只认华为私有协议 `maleoon_buffer_sharing` (v5)，不认标准 `zwp_linux_dmabuf_v1`。
   - `libmaleoon_wl_bridge.so` 在运行时将 `maleoon_buffer_sharing` 透明翻译为标准 `zwp_linux_dmabuf_v1`（`create_params` + `add` + `create_immed`），实现客户端到合成器的**零拷贝 DMA-BUF 提交**。
   - 自动还原 **华为 HEBC 32×4 压缩双平面布局**（modifier `0x0900000000000002` 的 Header + Payload 双平面 offset/stride），使 KWin 通过 `eglCreateImageKHR` 无误导入。
   - 重定向 `drmOpen(NULL, "dpu_drm")` 至 `/dev/dri/renderD128` 绕过非 root `DRM_MASTER` 认证限制。
   - 兼容通过 `dlopen(..., RTLD_LOCAL)` 加载 Wayland 的插件程序（如 `fcitx5`、Python/Qt6 插件），并实现带 `user_data`/`tag` 即时清理的延迟销毁引用计数，消除关窗/注销时的竞态与悬空指针。
2. **EGL 1.5 与上下文兼容（`src/maleoon_egl_shim.c`）**
   - 补全 `eglGetPlatformDisplay`、`eglCreatePlatformWindowSurface`、`eglCreateImage`、`eglCreateSync` 等 EGL 1.5 入口及 `eglGetProcAddress` 拦截。
   - 自动将 Qt6/GTK4 的默认配置与上下文探测回退至 Maleoon 910 ES 2/3 上下文；当调用方明确请求桌面 OpenGL profile（`EGL_CONTEXT_OPENGL_PROFILE_MASK = 0x30FD`，例如 `Xwayland` 探测桌面 GL 3.1 Core）时严格返回 `NULL`，避免错误地将 GLES 上下文冒充桌面 GL 返回。
   - 自动识别并安全拒绝 X11/XCB Display（如 `xwaylandvideobridge` 等 X11 应用），避免误入 Wayland 驱动导致崩溃。
3. **GLES 3.2 扩展与着色器兼容（`src/maleoon_gles2_shim.c`）**
   - 补报 GLES 3.0 核心扩展名（`GL_EXT_unpack_subimage`、`GL_EXT_map_buffer_range`）。
   - 为 `#version 300 es` 中残留的 `texture2D` 自动注入 `#define texture2D texture`，修复 KWin 毛玻璃/模糊着色器在毕昇 GPU 编译器下的编译失败。
4. **GBM 21+ 接口兼容（`src/maleoon_gbm_shim.c`）**
   - 补全 `gbm_bo_create_with_modifiers2`、`gbm_surface_create_with_modifiers2`、`gbm_bo_get_fd_for_plane`（含 `drmPrimeHandleToFD` 回退）、`gbm_bo_get_bpp`、`gbm_device_get_format_modifier_plane_count`、`gbm_format_get_name`，并兼容剥离驱动不支持的 `GBM_BO_USE_LINEAR` 标志（对 Fedora 45 系统 `libgbm.so.1` / `libEGL.so.1` / `libwayland-egl.so.1` 导出符号达到 **100% 覆盖**，避免 `xdg-desktop-portal` 录屏/屏幕共享等组件在加载期报 `symbol lookup error`）。
5. **KWin / `hisi-dpu-drm` / Xwayland 显示适配与目录隔离（`config/`）**
   - **`KWIN_DRM_USE_MODIFIERS=0`**：`hisi-dpu-drm` 内核驱动声明支持 `ADDFB2_MODIFIERS`，但平面 `IN_FORMATS` 的 modifier 列表为空（`count_modifiers=0`），会导致现代 KWin 6 无法创建 DRM 扫描输出缓冲而直接黑屏。本项目的 `config/environment.d/90-kwin-hisi-drm.conf`、`config/profile.d/kwin-hisi-drm.sh` 及 KWin drop-in 会自动设置 `KWIN_DRM_USE_MODIFIERS=0` 以解决黑屏问题。
   - **`KWIN_COMPOSE=O2ES` 与 `KWIN_DISABLE_VULKAN=1`**：强制 KWin 合成器使用 Maleoon 910 GLES 3.2，并防止 KWin 初始化时加载 `libhvgr.so` 抢占 `/dev/dri/card0` 导致 `Device or resource busy`（不影响客户端应用正常使用 Vulkan 1.2）。
   - **`XWAYLAND_NO_GLAMOR=1`（修复 X11 应用花屏）**：上游发行版 `Xwayland` 缺少华为/麒麟原厂的 `glamor_get_soc_type` 专有补丁，开启 Glamor 时对 24-bit（`XR24`）非 32 像素对齐窗口（如蓝信等 Qt5/CEF/X11 应用）会在 Maleoon 910 HEBC 缓冲上产生色彩异常、边缘 32×4 块花屏或 `Error getting buffer`。在 KWin drop-in 中设置 `XWAYLAND_NO_GLAMOR=1` 使 `Xwayland` 改用 `wl_shm` 提交并由 KWin 用 GPU 硬件合成上屏，彻底避免 X11 应用花屏，且不影响任何原生 Wayland 应用的硬件加速。
   - **Plasma Login Manager 支持**：提供 `plasma-login-kwin_wayland`、`plasma-login`、`plasma-wallpaper` 三个 systemd user drop-in 与 `/dev/dri/renderD*` udev 权限规则，让 KDE Plasma 6 登录界面同样启用硬件加速。
   - **QtWebEngine 白屏规避**：在 Plasma Wayland 会话环境中自动附加 `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu-compositing`，避免基于 QtWebEngine 的应用网页白屏（Qt Quick 本体仍保留硬件加速）。
   - **清除 `kwin_wayland` 的 `cap_sys_nice` 能力位**：避免 `AT_SECURE=1` 使动态链接器忽略隔离目录的 `LD_LIBRARY_PATH`（安装脚本与 RPM 升级触发器均会自动处理）。
   - **目录隔离与安全回退**：所有驱动与垫片库隔离在 `/usr/lib64/maleoon910/` 与 `/usr/lib64/maleoon910-gles/`，仅在 Plasma Wayland 会话且检测到 `/dev/hvgr0` 时按需加载，注销时自动清理 `systemd --user` 环境变量，不污染系统全局图形库。

---

## 兼容性声明

### 1. 芯片与机型兼容性

| 硬件平台 / 擎云机型 | GPU 与内核设备 | 支持状态 | 说明 |
| :--- | :--- | :---: | :--- |
| **麒麟 9000C 机型**<br>（如擎云 W515x / W585x / L540 等） | **Maleoon 910**<br>`/dev/hvgr0` + `hisi-dpu-drm` | **已验证支持** | 已在麒麟 9000C + 原厂 `5.10.97-33-9000c` 内核上完整实测通过。跨批次机器请务必使用 `extract-blobs.sh` 从各自原厂分区提取匹配内核的闭源库与固件。 |
| **其他 Maleoon 架构麒麟 SoC**<br>（如 Maleoon 910 衍生版 / 920 等） | **Maleoon 家族**<br>`/dev/hvgr0` + `libGFX_hisi` | **未实测 / 理论可适配** | 必须提取目标设备自身的闭源驱动与固件，并复核 `busid` 及 HEBC modifier 双平面布局公式；欢迎同架构设备用户实测反馈或提交 PR。 |
| **麒麟 9006C / 麒麟 990 机型**<br>（如擎云 L420 / L410 / W515） | **ARM Mali-G78 / Mali-G76**<br>`/dev/mali0` | **不支持** | GPU 硬件架构、内核驱动（Mali `kbase`）与闭源用户态库（`libmali`）完全不同，本项目无法直接使用。 |
| **鲲鹏 920 + 独显机型**<br>（如擎云 W510 / W525 等） | **AMD / 景嘉微 / 其他独立显卡** | **不适用** | 使用标准独立显卡驱动栈（如 `amdgpu` + Mesa），无需本项目。 |

### 2. 内核与发行版兼容性

- **内核要求**：**必须**运行包含华为 `hvgr`（`/dev/hvgr0`）与 `hisi-dpu-drm`（`/dev/dri/card0`、`/dev/dri/renderD128`）驱动的原厂内核（实测基线：`5.10.97-33-9000c`）。主线 Linux 内核因无 Maleoon 910 内核驱动，无法启用硬件加速。
- **已实测系统**：**Fedora 45 (`aarch64`) + KDE Plasma 6.8 (Wayland)**。
- **其他 aarch64 发行版**：如 Fedora 42–44、Debian、Ubuntu、Arch Linux ARM、openSUSE 等理论上均可使用（执行 `make` 在目标系统本机重编全部 6 个垫片即可）。若使用非 KDE 桌面（如 GNOME Mutter、Sway、Hyprland），需按对应合成器调整 `config/` 中的环境变量注入方式。

### 3. 图形栈与应用支持现状

| 组件 / 应用类别 | 状态 | 说明 |
| :--- | :---: | :--- |
| **`kwin_wayland` 合成器 / Plasma Login** | **硬件加速** | Maleoon 910 GLES 3.2 硬件合成，支持半透明、毛玻璃模糊特效与 Plasma Login 登录界面 |
| **`plasmashell` / Qt6 Quick / Kirigami** | **硬件加速** | Maleoon 910 + HEBC 双平面零拷贝 DMA-BUF（如桌面、任务栏、`systemsettings`、`ksplashqml`） |
| **GTK4 / GSK 应用** | **硬件加速** | Maleoon 910 + HEBC 双平面零拷贝 DMA-BUF（如 `zenity`、libadwaita 应用） |
| **`Xwayland`（X11 应用）** | **兼容稳定（`wl_shm`）** | 默认设置 `XWAYLAND_NO_GLAMOR=1` 绕过上游 Glamor 在 Maleoon 910 上对 24-bit `XR24` 窗口的花屏问题（窗口合成仍由 KWin 硬件加速） |
| **Vulkan 1.2 应用（X11 & Wayland）** | **硬件加速** | 通过 `/etc/vulkan/icd.d/maleoon_vulkan.json` 直接调用 `libhvgr.so` |
| **`fcitx5` / QtWidgets / X11-XCB / Python GUI** | **兼容稳定** | 已修复 `RTLD_LOCAL`、X11 EGL 误入及关窗悬空指针问题，实测无崩溃 |
| **Firefox WebRender / X11 GLX 3D 应用** | **软件回退** | 华为驱动无原生 GLX 且缺少部分 Firefox 所需 EGL 扩展，安全回退至软件渲染（窗口合成仍走 KWin 硬加速） |

---

## 快速开始

### 前置条件
- 目标 Linux 系统已安装 `gcc`、`make`、`libcap`（`setcap`）、`libwayland-client`、`libdrm`，并运行带 `/dev/hvgr0` 与 `hisi-dpu-drm` 的原厂内核。

### 步骤 1：从你本机原厂麒麟 / UOS 分区提取闭源驱动

**情况 A：直接在原厂麒麟 / UOS 系统中提取并导出本地私有包**
```bash
git clone https://github.com/meanlint/maleoon910-wayland-compat.git
cd maleoon910-wayland-compat
./scripts/extract-blobs.sh --from / --pack
# 生成 dist/maleoon910-blobs-local.tar.gz（仅限本机跨分区自用，勿上传公开仓库）
```
切到目标系统（如 Fedora）后恢复闭源包：
```bash
./scripts/extract-blobs.sh --from-tarball /path/to/maleoon910-blobs-local.tar.gz
```

**情况 B：在 Fedora / 目标 Linux 中直接挂载原厂分区提取**
```bash
sudo mkdir -p /mnt/kylin
sudo mount -o ro /dev/<你的原厂系统根分区> /mnt/kylin
./scripts/extract-blobs.sh --from /mnt/kylin
sudo umount /mnt/kylin
```

### 步骤 2：编译并安装

**方式一：直接编译安装（适用于任意 aarch64 发行版）**
```bash
make
sudo ./scripts/install.sh
```
> 若从原厂系统跨分区安装到挂载在 `/mnt` 的目标发行版，可执行 `sudo ./scripts/install.sh --target /mnt`。

**方式二：在 Fedora 上打成本地个人 RPM 安装（推荐，含 `kwin-wayland` 升级自动触发器）**
```bash
sudo dnf install rpm-build gcc make
./scripts/build-rpm.sh
sudo dnf install --nogpgcheck ./dist/maleoon910-wayland-compat-*.aarch64.rpm
```
> RPM 内置 `%transfiletriggerin -- /usr/bin/kwin_wayland`：日后 `dnf upgrade` 升级 `kwin-wayland` 时会自动重新清除 `cap_sys_nice`，防止硬件加速失效。

### 步骤 3：验证硬件加速

重启或重新登录 **KDE Plasma (Wayland)** 后，在终端运行内置只读自检命令：
```bash
maleoon910-verify
```
或手动查看：
```bash
eglinfo -p wayland | grep -E "vendor|renderer|version"
vulkaninfo --summary
```
正常输出应包含：
- `EGL vendor string: HUAWEI`
- `OpenGL ES profile renderer: Maleoon 910`
- `OpenGL ES profile version: OpenGL ES 3.2 B250`
- Vulkan 设备列表出现 `Maleoon 910`

如需排查发行版升级后系统 Mesa/GLVND 是否新增了未覆盖符号，可运行符号审计脚本：
```bash
./scripts/audit-symbols.sh
# 或安装后执行: /usr/share/maleoon910-wayland-compat/audit-symbols.sh
```

---

## 调试与一键卸载

- **调试日志**：给单个应用加 `MALEOON_WL_DEBUG=1` 启动即可查看桥接与 EGL 垫片日志（默认静默无输出）。
- **单应用绕过**：如遇强依赖桌面 OpenGL（如 OBS Studio）或 WebGL 异常的应用，可单独用 `LD_PRELOAD= LD_LIBRARY_PATH= <应用>` 启动（OBS 可额外加 `VK_ICD_FILENAMES=/dev/null`）。
- **仅临时关闭客户端桥接（保留 KWin 硬合成）**：`sudo rm -f /etc/xdg/plasma-workspace/env/90-maleoon910.sh`
- **完整卸载**：
  - RPM 安装：`sudo dnf remove maleoon910-wayland-compat`
  - 脚本安装：`sudo ./scripts/uninstall.sh`

## License

本项目原创源码、构建脚本与配置模板采用 [MIT License](LICENSE) 开源。
