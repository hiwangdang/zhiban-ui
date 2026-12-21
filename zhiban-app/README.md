# 智伴助手 App (`zhiban-app`)

无需电脑，直接用手机通过局域网控制与配置智伴机器人 1X。

## 方式一：免电脑零安装直连（推荐，iOS / Android 通用）

`zhiban_ui` 已内置 HTTP 控制与配置服务（端口 `9002`），且 `deploy_usb.py` 会将本 App 自动部署到机器人 `/var/upgrade/webapp/index.html`。

1. 确保手机与机器人连接在**同一个 WiFi**；
2. 在机器人「外观与系统设置 → 系统与电源」页查看本机地址（如 `http://192.168.31.33:9002`）；
3. 手机浏览器（Safari / Chrome）打开该地址，即可零配置控制与管理全部功能；
4. 点击浏览器「分享 → 添加到主屏幕」（或 Chrome「安装应用」），即可在手机桌面生成独立图标，全屏像原生 App 一样使用。

## 方式二：打包原生 Android APK / iOS App（Capacitor）

如需分发独立安装包，可在装有 Node.js 与 Android Studio / Xcode 的环境执行：

```bash
cd zhiban-app
npm install
npx cap add android   # 或 npx cap add ios
npx cap sync
npx cap open android  # 在 Android Studio 中编译 APK
```

## 方式三：本地调试预览

```bash
python3 zhiban-app/serve.py 8090
```

打开后在顶部填入机器人 IP（如 `192.168.31.33:9002`）即可跨域直连。

## 支持功能一览

- **设备遥控**：电量/存储监控、立即休眠、唤醒屏幕、重启设备、安全关机、屏幕亮度/系统音量实时调节、4 套主题切换、长辈陪伴模式、自动休眠定时、语音唤醒/中止、电台远程播放控制、屏幕消息推送
- **配置管理**：自定义网络 FM 电台、每日待办、闹钟管理、学习闪卡（英语/古诗）、Home Assistant 智能家居配置（保存即热生效）
- **媒体上传**：手机选图前端自动缩放压缩至 800×480 JPEG 上传相册、上传电子书 (`.txt`)、上传 MP3 音乐/LRC 歌词、机器人与 TF 卡文件浏览与删除
- **长辈关怀**：吃药定时提醒、亲情留言直达桌面、血压/心率/血糖健康日记、紧急联系人配置
