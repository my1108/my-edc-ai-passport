<p align="right">
  <strong>简体中文</strong> · <a href="ai-usage.md">English</a>
</p>

# AI 用量

从应用列表打开 **AI Usage**，可查看 Codex、Claude Code 和 Antigravity 的剩余额度。每张卡片显示 5 小时和每周窗口的剩余百分比及距重置的时间。缺少窗口时显示 `--`。数据时效从来源记录的时间开始计算，超过 30 分钟时以琥珀色显示。

页面可见且屏幕点亮时，Passport 每分钟向桥接程序查询一次。短按 **OK** 立即刷新，长按 **OK** 返回应用列表。桥接程序无法连接时，应用保留上次读取的数据并显示 `Offline`。

## 运行桥接程序

1. 在运行这些 AI 工具的电脑上使用 Python 3.11 或更新版本。将电脑和 Passport 连接到同一个 Wi-Fi 网络。
2. 在本仓库中，用电脑的局域网 IP 地址启动桥接程序。如果电脑的 IP 地址为 `192.168.1.23`，运行以下命令。

   ```powershell
   python tools/usage_bridge.py --bind 192.168.1.23
   ```

3. 打开 Passport 的 **Setup** 页面，在 **Usage bridge address** 中输入 `192.168.1.23:8765`。保存后打开 **AI Usage**。清除地址时，将输入框留空后保存。

桥接程序默认使用 8765 端口。如需更换，传入 `--port`，并在 Setup 中填写相同端口。设备无法连接时，请检查 IP 地址是否有变，以及电脑是否允许该网络上的入站连接。桥接程序在选定的网络接口上使用 HTTP，通过 `GET /usage` 返回数值和简短状态信息。请在可信网络上运行。

额度窗口的 `resets_at` 为 `0` 时，表示已有用量读数，但重置时间未知。应用显示百分比，倒计时留空。

## 数据来源

| 服务 | 来源 |
| --- | --- |
| Codex | 读取本地 `~/.codex/sessions/` 日志中最新的匹配计数事件，以事件时间作为读取时间。会话文件存放在其他目录时，可使用 `--codex-home`。 |
| Claude Code | 读取 `~/.claude.json` 中的 `cachedUsageUtilization`。缓存会在使用 Claude Code 时更新，并以 `fetchedAtMs` 计算数据时效。可使用 `--claude-config` 指定其他文件。 |
| Antigravity | 可在 Windows 上启用。卡片显示 Gemini 用量。5 小时窗口采用带重置时间且剩余额度最低的 Gemini 模型额度桶。每周窗口采用汇总接口中明确标为每周的 Gemini 额度桶。汇总结果没有 Gemini 每周额度时，每周窗口显示 `--`。 |

Claude Code 的缓存没有公开文档，可能消失。桥接程序无法读取额度时会显示 `no cached usage`。符合条件的订阅用户收到首条 API 响应后，也可通过 Claude Code 状态栏输入中的 `rate_limits.five_hour` 和 `rate_limits.seven_day` 字段查看额度。这些字段有官方文档。[Claude Code 状态栏](https://code.claude.com/docs/en/statusline#rate-limit-usage)

要启用 Antigravity，请使用登录 Antigravity 的 Windows 用户运行桥接程序，并在启动命令中添加 `--antigravity`。桥接程序从 Windows 凭据管理器读取现有访问令牌，仅在内存中使用令牌，每 5 分钟最多向 Google 发出两次 HTTPS 额度查询。汇总查询使用 Antigravity 缓存的项目 ID。无法获取汇总数据时，桥接程序仍可显示 Gemini 的 5 小时额度。登录过期时，可打开 Antigravity 刷新登录。这些内部接口可能发生变化或停止工作。

如果已经在 Passport 上使用 AI Usage，请先更新固件，再用此版本重启桥接程序，使设备能够读取重置时间未知的额度窗口。

某个服务的数据读取失败时，相应卡片会显示提示。Passport 收到百分比、时间戳、服务名称和简短错误信息。桥接程序的响应不包含账户信息或凭据。
