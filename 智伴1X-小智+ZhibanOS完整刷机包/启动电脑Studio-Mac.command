#!/bin/bash
ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT_DIR/zhiban-studio"

read -r -p "请输入机器人的局域网 IP（可在机器人「外观设置-系统与电源」查看，如 192.168.1.50）: " ROBOT_IP
if [ -z "$ROBOT_IP" ]; then
    echo "未输入 IP，已取消。"
    exit 1
fi
echo "正在启动 ZhibanOS Studio（打开浏览器访问 http://localhost:3001）..."
python3 studio_server.py --robot "$ROBOT_IP" --port 3001 --ws-port 8765
echo ""
read -n 1 -s -r -p "按任意键关闭窗口..."
echo ""
