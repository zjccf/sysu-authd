# sysu-authd

面向中山大学校园网的 OpenWrt 有线认证插件。支持标准 802.1X / EAP-MD5、认证后的 DHCP、断线重连和 LuCI 管理。

[下载 v2.0 单包版](https://github.com/zjccf/sysu-authd/releases/tag/v2.0-2) · [版本更新](CHANGELOG.md)

## 安装和使用

1. 下载 `sysu-authd_2.0-2_arm_cortex-a7_neon-vfpv4.ipk`。安装包包含认证服务和 LuCI 网页。预编译包适用于使用 `opkg` 的 OpenWrt 和 `arm_cortex-a7_neon-vfpv4` 架构，其他架构请使用对应固件的 SDK 构建。
2. 将安装包上传到路由器的 `/tmp/`，通过 SSH 安装或升级。

   ```sh
   opkg update
   opkg install /tmp/sysu-authd_2.0-2_arm_cortex-a7_neon-vfpv4.ipk
   ```

3. 用 HTTPS 登录路由器的 LuCI，打开 **网络 → SYSU Auth**。输入校园网 NetID 和密码，点击 **保存并连接（Save and connect）**。插件会发起认证并启用开机自启。
4. 在首页查看在线状态、IP 和错误。需要更换账号时点击 **编辑账号（Edit account）**。WAN 接口或设备需要调整时，打开 **设置 → 连接**。默认使用 `wan`，设备留空时自动解析。

从双包版升级时，安装新版 `sysu-authd` 会自动替换独立的 `luci-app-sysu-authd`，并保留已有的 UCI 配置和凭据。网页保存的凭据位于 `/etc/sysu-authd/credentials`，权限为 `0600`。旧版 UCI 用户名和 `password_file` 在尚未通过网页保存凭据时继续有效。需要锐捷私有保活的校园网端口仍待适配。

## 界面预览

![首次打开时填写 NetID 和校园网密码的页面](1.png)

![认证在线时的状态页](2.png)

## 构建和排查

在项目根目录运行以下命令。每次构建生成一个 `.ipk`，默认输出到 `dist/openwrt/`。

```sh
make check
SDK=/path/to/openwrt-sdk ./scripts/build-openwrt.sh
```

如需手动选择交叉编译参数，可设置 `TOOLCHAIN`、`TARGET_STAGING`、`TARGET_CROSS`、`PKG_ARCH` 和 `OUT_DIR`。OpenWrt SDK 原生包定义位于 `openwrt/`，将其中内容放到 SDK 的 `package/sysu-authd/`，把根目录的 `Makefile` 和 `src/` 复制到该包的 `source/` 子目录，再执行 `make package/sysu-authd/compile V=s`。

路由器上的服务状态和日志可用以下命令查看。

```sh
ubus call sysu-authd status
logread -e sysu-authd
```
