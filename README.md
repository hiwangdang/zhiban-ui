# ZhibanOS / 智伴UI（智伴 1X 第三方桌面系统）

> **本仓库为博主「李明殊」的作品**，包含智伴机器人 1X（GS705B）的 ZhibanOS 第三方桌面源码、电脑端 Studio 管理平台、手机直连后台、小智语音集成组件以及完整一键刷机包。
>
> **本系统开源免费，如果你是付费购买的，替我去骂这些无良的商家。**

## 下载完整刷机包

请前往本仓库 **[Releases](https://github.com/howill-tech/zhiban-ui/releases)** 页面下载最新刷机包压缩包（`zhiban-1x-xiaozhi-zhibanos-flash-package.zip`），解压后查看包内的 `00-请先看我-刷机与使用全攻略.md`，按说明双击对应系统的「一键刷机」脚本即可。

## 目录结构

| 目录 | 说明 |
| --- | --- |
| `zhiban-ui/` | ZhibanOS 桌面 C 源码（`src/`、`mp_cli/`、`third_party/`、`tools/`、`docs/` 及部署脚本） |
| `zhiban-studio/` | 电脑端内容与语音服务 Studio（`:3001` / `:8765`，提供整句 TTS、K12 词库与绘本管理） |
| `zhiban-app/` | 手机直连控制后台 Web App（机器人端 `:9002`） |
| `xiaozhi-zhiban/` | 小智语音助手与 `xwebd` 设备侧集成组件 |
| `智伴1X-小智+ZhibanOS完整刷机包/` | 解压态完整一键刷机包（含 `flash_tool.py`、`firmware/`、默认题库与 168 个绘本离线音频） |

## 本版更新要点（v1.1）

- **绘本故事离线可用**：预置全部 12 册绘本 / 睡前故事（54 页、中英双语、慢速/中速/睡前三种语速）共 **168 个离线 MP3 缓存**；即使未配置 `studio.conf` 也能直接本地播放。
- **修复绘本静默失败与暂停推进 Bug**：在 `sound_fx` 增加 `sound_fx_last_failed()` 失败状态区分，失败时不再静默跳页，而是在底部状态栏红色提示；修复暂停后误判句尾导致跳到下一段/下一页的问题。
- **修复英语学堂与古诗文朗读失效**：新增 `sound_fx_play_mp3_url_fb()`（含 2 秒非阻塞连接超时），当电脑端 Studio 未启动时自动回退至有道词典在线接口播放单词/短词组并缓存到本地。
- **优化刷机脚本**：`flash_tool.py` 使用标准库 `tarfile` 批量推送离线音频缓存，完整刷机与仅更新桌面模式均会同步。

## 自行编译 `zhiban_ui`

本仓库不包含体积较大的 Zig 交叉编译工具链，请自行下载 `zig`（实测可用版本 `0.14.1`）后执行：

```bash
cd zhiban-ui
zig cc -target arm-linux-musleabihf -static -Os -s \
  -std=gnu11 -ffunction-sections -fdata-sections -Isrc -Ithird_party \
  -o build/zhiban_ui src/*.c -lm -lpthread -Wl,--gc-sections
```

## 致谢

- 作者：**李明殊**
- 本项目整合了 `xiaozhi-zhiban` 等开源组件，相应许可说明见 `xiaozhi-zhiban/LICENSE`。
