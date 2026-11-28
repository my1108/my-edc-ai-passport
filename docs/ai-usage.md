<p align="right">
  <a href="ai-usage.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# AI Usage

Open **AI Usage** from the Apps tray to see remaining usage for Codex, Claude
Code, and Antigravity. Each card shows the remaining percentage and time to
reset for the 5-hour and weekly windows. A missing window displays `--`. The
age is measured from the source reading. A reading older than 30 minutes
appears in amber.

The Passport polls the bridge once a minute while the page is visible and the
screen is awake. Press **OK** to refresh, or hold **OK** to return to Apps.
If the bridge becomes unreachable, the app keeps the last reading and shows
`Offline`.

## Run the bridge

1. On the PC that runs your AI tools, use Python 3.11 or later. Connect the PC
   and the Passport to the same Wi-Fi network.
2. In this repository, start the bridge with the PC's LAN IP address. For
   example, if your PC is at `192.168.1.23`, run:

   ```powershell
   python tools/usage_bridge.py --bind 192.168.1.23
   ```

3. Open the Passport's **Setup** page and enter `192.168.1.23:8765` in
   **Usage bridge address**. Save it and open **AI Usage**. To clear the
   setting, save the field empty.

The bridge uses port 8765 by default. For a different port, pass `--port` and
use the same port in Setup. If the device cannot reach the bridge, check that
the address is still current and that the PC allows inbound connections to
the port on that network. The bridge uses HTTP on the chosen interface and
returns numeric usage readings and short status messages at `GET /usage`.
Keep it on a network you trust.

A quota window with `resets_at: 0` has a usage reading and an unknown reset
time. The app shows the percentage and leaves the countdown blank.

## Data sources

| Provider | Source |
| --- | --- |
| Codex | The latest matching token count event in local `~/.codex/sessions/` rollouts. The event timestamp is the reading time. Use `--codex-home` if your session files live elsewhere. |
| Claude Code | `cachedUsageUtilization` in `~/.claude.json`. The cache refreshes while Claude Code is in use, and its `fetchedAtMs` timestamp determines the reading age. Use `--claude-config` for a different file. |
| Antigravity | Optional on Windows. The card shows Gemini usage. The 5-hour reading uses the Gemini model bucket with the least remaining quota and a reset time. The weekly reading uses the labeled Gemini weekly buckets in the quota summary. Weekly displays `--` when the summary has no Gemini weekly bucket. |

The Claude Code cache is undocumented and can disappear. The bridge displays
`no cached usage` if it cannot read a quota from it. Claude Code also offers
documented `rate_limits.five_hour` and `rate_limits.seven_day` fields in
statusline input for eligible subscriptions after the first API response. Those
fields provide an alternative way to view the limits. [Claude Code statusline](https://code.claude.com/docs/en/statusline#rate-limit-usage)

To enable Antigravity, run the bridge as the Windows user who signed into
Antigravity and add `--antigravity` to the startup command. The bridge uses the
existing access token from Windows Credential Manager in memory for up to two
HTTPS quota requests to Google per five minutes. The quota summary uses
Antigravity's cached project ID. When the summary is unavailable, the bridge
can still show the Gemini 5-hour reading. Open Antigravity to refresh an
expired sign-in. The internal endpoints may change or stop working.

If you already use AI Usage on a Passport, update its firmware before
restarting the bridge with this version so it can read unknown reset times.

Provider data failures appear on the affected card. The Passport receives
percentages, timestamps, provider labels, and short errors. Account details
and credentials stay out of the bridge response.
