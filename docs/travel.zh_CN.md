<p align="right">
  <strong>简体中文</strong> · <a href="travel.md">English</a>
</p>

# FoloTravel 行程

FoloTravel 把 AI Passport 变成随身旅行助手。第一个模块是行程：根据保存在设备上的行程，一眼回答“我接下来要做什么？”。行程加载后不需要手机、Wi-Fi 或蓝牙。天气、实时交通状态、汇率、通过 BLE 与手机同步以及 AI 助手都在计划中，不属于本模块；[架构](#架构)为它们各留了位置。

## 界面与按键

设备开机后直接进入 **Now** 页面（`CONFIG_TRAVEL_OPEN_AT_BOOT`）。它同时是[应用列表](home-screen.zh_CN.md#界面与按键)中的 **Travel** 项。没有保存 Wi-Fi 时，仍会先打开首次 Setup。

| 页面 | 内容 |
| --- | --- |
| Now | 状态栏显示行程当地时间与日期，主体显示以下之一：`NOW`（进行中的活动、时间段、`Ends in`）、`NEXT`（开始时间、`Leave in` / `Leave now` 或 `Starts in`）、`Today complete`、`No plans today`、`<N> days` / `until <trip>`、`Trip complete`、`Clock not set` 或 `No trip loaded` |
| Menu | `Today`、`Tomorrow`、`Trip`、`Bookings` |
| Today / Tomorrow / 任意一天 | 每行显示时间、标题和彩色活动类型条。已完成的显示为灰色并带对勾，进行中的为绿色，已取消或已错过的带删除线，有变更的带警告符号 |
| Details | 标题、时间或 `No fixed time`，以及适用的状态。`Leave by` 显示最晚出发时间。`Where` 显示地点名称或地址。交通活动可显示 `Route` 和包含站台的 `Service`。`Booking` 显示预订号或订座号。有备注时显示 `Notes` |
| Trip | 每天一行，显示日期和主要地点，例如 `JAN 9  Toyako` |
| Bookings | 显示带预订号或订座号的活动日期和标题 |

| 位置 | `UP` | `DOWN` | 短按 `OK` | 长按 `OK` | 长按 `UP` |
| --- | --- | --- | --- | --- | --- |
| Now | Today | 当前所示活动的详情 | Menu | 应用列表 | - |
| Menu | 上一行 | 下一行 | 打开 | Now | Now |
| Trip、某一天、Bookings | 上一行 | 下一行 | 打开 | 返回上一页 | Now |
| Details | 向上滚动 | 向下滚动 | 标记完成 / 撤销 | 返回上一页 | Now |

在 [USB 串口控制台](#通过-usb)运行 `travel status` 可查看行程、同步、存储和时钟信息。

列表停在第一行和最后一行，不会循环。活动类型显示为带短词的彩色标签（`RAIL`、`FLY`、`STAY`、`EAT`、`SEE`、`SHOP`、`WALK`、`BUS`、`RIDE`、`EVENT`、`FREE`、`PLAN`），因为内置字体没有交通或餐饮符号。标题中的箭头（如 `Toya → Hakodate`）用字体自带的箭头符号绘制。字体无法绘制的文字尽量显示为 ASCII（`Zürich` 显示为 `Zurich`），否则显示为 `?`；内置 CJK 子集约含 1000 个常用汉字和假名。

屏幕休眠和深度睡眠与[主屏](home-screen.zh_CN.md#界面与按键)相同。从深度睡眠唤醒后，约 2 到 3 秒回到 Now 页面。

## 架构

```text
        travel_ui            LVGL 界面（仅固件）
            │
            ▼
        travel_nav           当前页面、当前行、按键处理
            │
            ▼
      travel_service         Now/Next 引擎、状态、查询
        │         │
        ▼         ▼
  travel_time   travel_sync ──► travel_store_t（ItineraryStorage）
        │         │                   └─ travel_storage.c：NVS 分区 "travel"
        ▼         ▼
       travel_model  ◄── travel_json（解析并校验 trip.json）
```

`travel_app.c` 把这些模块接入固件：它持有已加载的行程、提供时钟，并注册应用和串口命令。除 `travel_ui.c`、`travel_app.c` 和 `travel_storage.c` 外，其余都是不依赖 ESP-IDF 或 LVGL 的纯 C 代码，可在主机测试中运行。

其他模块加入后的规划结构。每个新模块都位于行程旁边并读取它，都不写入行程：

```text
                Phone Companion
                      │
                     BLE
                      │
                      ▼
                Sync Service            travel_sync：接收、校验、保存
                      │
          ┌───────────┼───────────┐
          ▼           ▼           ▼
      Itinerary    Weather     Transport
          │           │           │
          └───────┬───┴──────┬────┘
                  ▼          ▼
               Travel Service
                    │
                    ▼
                   UI
```

| 未来模块 | 已具备的基础 |
| --- | --- |
| BLE 同步 | `travel_rx_*` 可从任意传输方式分片接收文档；`travel_sync_trip` 负责校验、保存和重新加载。BLE 服务只需调用它们 |
| 天气 | 活动带有 `latitude`、`longitude`、`city`、`location_name` 和开始时刻 |
| 实时交通 | 活动带有 `operator`、`service_name`、`service_number`、`origin`、`destination`、`platform`、计划时间和订座号。实时数据将使用按活动索引的独立表，以保留原始计划值 |
| 货币 | 行程带有 `home_currency` 和 `destination_currency`；UI 中没有写死任何货币 |
| 来自手机的状态 | 记录可带 `status`；`changed`、`cancelled` 和 `missed` 已有对应显示 |

## 数据模型

一个行程是一份 JSON 文档，最大 24 KB（[示例](../main/travel_sample_trip.json)）：

```json
{
  "schema_version": 1,
  "trip": {
    "id": "hokkaido-2027",
    "name": "Hokkaido 2027",
    "timezone": "Asia/Tokyo",
    "utc_offset_minutes": 540,
    "start_date": "2027-01-06",
    "end_date": "2027-01-12",
    "home_currency": "AUD",
    "destination_currency": "JPY"
  },
  "days": [
    {
      "date": "2027-01-10",
      "primary_location": "Hakodate",
      "locations": ["Toyako", "Hakodate"],
      "activities": [
        { "id": "act-001", "type": "hotel", "title": "Check out", "start_time": "09:00" },
        {
          "id": "act-002", "type": "train", "title": "Toya → Hakodate",
          "start_time": "10:17", "end_time": "12:08", "leave_by": "09:40",
          "origin": "Toya Station", "destination": "Hakodate Station",
          "service_name": "Hokuto", "service_number": "10", "notes": "Reserved seat"
        }
      ]
    }
  ]
}
```

| 层级 | 字段 | 说明 |
| --- | --- | --- |
| 根 | `schema_version` | 必填，且必须为 `1`。更新的版本会被拒绝 |
| trip | `id`、`name`、`start_date`、`end_date` | 必填 |
| trip | `timezone`、`utc_offset_minutes` | 除非时区是内置的无夏令时时区之一（如 `Asia/Tokyo`），否则必须给出偏移 |
| trip | `home_currency`、`destination_currency` | 可选 |
| day | `date` | 必填，不可重复 |
| day | `primary_location`、`locations` | 可选。`locations` 列出一天中的多个地点 |
| day | `utc_offset_minutes` | 可选：处于另一时区的一天 |
| activity | `title`、`location_name`、`type` | 至少提供其一 |
| activity | `type` | `transport`、`hotel`、`sightseeing`、`food`、`shopping`、`flight`、`train`、`bus`、`walking`、`event`、`free_time`、`other`。未知类型按 `other` 显示 |
| activity | `start_time`、`end_time`、`leave_by` | `HH:MM` 或 `YYYY-MM-DDTHH:MM`。小时 `24` 到 `47` 表示同一行程日的午夜之后。结束时间早于开始时间时视为次日。没有 `start_time` 表示未定时间 |
| activity | `departure_time`、`scheduled_departure`、`scheduled_arrival` | 时刻表时间；缺少开始或结束时间时也用它们补上 |
| activity | `status` | `completed`、`missed`、`cancelled` 或 `changed`。`upcoming` 和 `active` 始终由设备计算 |
| activity | `address`、`city`、`notes`、`booking_reference`、`reservation_reference`、`transport_type`、`operator`、`service_name`、`service_number`、`origin`、`destination`、`platform`、`latitude`、`longitude`、`id` | 可选 |

未知字段会被忽略，因此更新的手机应用可以发送更多内容而不影响本固件。JSON 格式错误、版本不符、日期或时间无效、日期重复，或行程超出设备上限（21 天、96 个活动、8 KB 文本）时，会连同原因一起被拒绝，设备上已有的行程保持不变。

在内存中，行程只解析一次并存入固定结构（`main/travel_model.h`）：每个字符串在文本池中只存一份，每个活动是一条 52 字节的记录，由偏移量和分钟值组成。整个行程约占 14 KB 静态 RAM，加载后不使用堆。加载时按日期排序各天，按开始时间排序活动。

## Now/Next 的选择

所有比较都使用绝对时间，从不比较时钟字符串。每个活动时间以当天 00:00 起的分钟数保存，并按当天的 UTC 偏移换算；当前时刻以 UTC 分钟传入。随后由 `main/travel_service.c` 中的 `travel_now()` 判定：

1. 未加载行程时，Now 显示 `No trip loaded`。已加载行程但时钟未设置时，显示 `Clock not set`。
2. **进行中**：已开始且尚未结束的活动。有重叠时，开始最晚的优先，其次是结束最早的。`free_time` 时段只在没有其他活动进行时显示。
3. **下一个**：整个行程中尚未开始的最早活动。已取消、已错过、已完成和 `free_time` 条目会被跳过。
4. 如果下一个活动属于今天，或安排在较早的行程日但在午夜后开始，Now 显示该活动和一条倒计时。设有 `leave_by` 时显示 `Leave in` 或 `Leave now`，其余情况显示 `Starts in`。
5. 如果下一个活动安排在之后的某天，且今天有过活动，Now 显示 `Today complete`。休息日显示 `No plans today`。两种情况都会显示下一个活动的日期、时间（如有）和标题。首个活动之前，Now 显示剩余天数和 `until <trip>`。
6. 没有进行中或待开始的活动时，Now 显示 `Trip complete`。

| 情况 | 行为 |
| --- | --- |
| 没有结束时间 | 持续一小时（酒店入住或退房为 15 分钟），或到下一个活动开始为止 |
| 跨午夜 | 午夜后仍是当前活动 |
| 午夜后出发 | 列在其行程日下，午夜后仍作为下一个活动提示 |
| 时区变化 | 每天有自己的偏移；Now 页面的时钟跟随当天 |
| 手动标记完成 | 立即算作已完成；标记与行程数据分开保存 |
| `leave_by` | 剩余 10 分钟或更少时，`Leave in` 变为橙色。到达最晚出发时间时显示 `Leave now`。Details 在 `Leave by` 一栏显示最晚出发时间 |
| 过去或未来的日期 | 可在 Trip 列表中浏览行程的每一天 |

状态在设备上计算：`upcoming`、`active` 和 `completed` 来自时钟，`completed` 也可来自手动标记，`cancelled`、`missed` 和 `changed` 来自数据。任何情况下都不会改写计划时间。

## 持久存储

被接受的 `trip.json` 按原样逐字节保存在名为 `travel` 的独立 64 KB NVS 分区（见 `partitions.csv`），同时保存上次同步时间和手动标记。默认的 24 KB NVS 分区容纳不下它，仍留给 Wi-Fi 和 Spotify 设置。NVS 先写入新副本再丢弃旧副本，因此同步过程中断电后保留的要么是旧行程，要么是新行程。

启动时 `travel_app_init()` 在显示启动之前读取并解析行程；不等待任何网络。同步时先解析新文档，只有有效时才保存。如果被拒绝或保存失败，会从存储中读回之前的行程。再次同步同一行程时保留手动标记，内容变化时清除。

UI 只通过 `main/travel_sync.h` 中的 `travel_store_t`（即 `ItineraryStorage` 接口）访问存储。用 `idf.py flash` 烧录会保留该分区。写入 `0x0` 的合并镜像可能重置默认 NVS（见[烧录与已存数据](development/engineering/firmware-layout.zh_CN.md#烧录与已存数据)）；该镜像约 2 MB，远在位于 `0x7F0000` 的 `travel` 分区之前结束，因此不会写入该区域，但这一点尚未在设备上验证。

## 加载行程

在手机应用就绪之前，行程通过 Setup 网页或 USB 串口控制台传入。两者最终走同一个校验、保存、重新加载的步骤。启用 `CONFIG_TRAVEL_SAMPLE_IF_EMPTY`（默认）时，没有行程的设备在首次启动时加载北海道示例。

### 通过手机或电脑浏览器

1. 在设备上打开 [Setup](home-screen.zh_CN.md#用手机设置)（主屏按 `OK`），并通过热点或家中 Wi-Fi 打开它显示的设置页面。
2. 在 **Trip** 区域选择一个 `trip.json` 文件，或把内容粘贴到文本框。**Load the board's trip into the box** 会取回设备上的行程，因此小改动只需编辑后再发送。
3. 按 **Send trip to the board**。页面显示 `Trip accepted: ...` 或带原因的 `Trip rejected: ...`，Setup 屏幕显示 `Trip updated`。被拒绝的行程不会影响设备上已有的行程。
4. 在设备上按 `OK` 关闭 Setup。

页面在发送前会检查文本是否为合法 JSON 且不超过 24 KB。与 Wi-Fi 和 Spotify 表单一样，行程接口（`GET` 和 `POST /api/trip`）只在 Setup 打开时可用，并需要页面的会话令牌，因此网络上的其他设备无法在无人操作时修改行程。与设置页面的其余部分相同，该页面在本地网络上使用普通 HTTP。

### 通过 USB

```bash
python tools/travel_push.py <PORT> main/travel_sample_trip.json
```

| 命令 | 作用 |
| --- | --- |
| `travel` 或 `travel status` | 已加载的行程、存储用量、上次同步、时钟以及接下来的活动 |
| `travel sample` | 加载内置示例行程 |
| `travel clear` | 清除行程 |
| `travel now 2027-01-08T14:26` | 假定当前为该时间（行程当地时间）。模拟时钟继续走动，状态栏显示橙色圆点标记 |
| `travel now real` | 回到真实时钟 |
| `travel begin <bytes>`、`travel data <base64>`、`travel commit`、`travel abort` | 分片发送文档；`tools/travel_push.py` 使用这些命令 |

## 构建、烧录与测试

```bash
./tools/validate.sh --static     # 仓库检查与主机测试
./tools/validate.sh --firmware   # ESP-IDF 5.5.3 构建与合并镜像检查
idf.py -p <PORT> flash monitor   # 保留已保存的设置和行程
```

工具链见[构建与测试](development/engineering/build-and-test.zh_CN.md)。分区表有变化，因此运行过旧版本的设备需要烧录一次包含新分区表的固件；`idf.py flash` 和合并镜像都会写入它。

`tests/test_travel.c` 覆盖日期运算、解析与校验、示例行程在固定时刻的 Now/Next 引擎、上述边界情况、导航，以及基于 RAM 存储的同步流程（包括被拒绝的数据和写入失败的存储）。

在设备上使用示例行程和 `travel now`：

| 模拟时间 | 预期的 Now 页面 |
| --- | --- |
| `2026-12-01T09:00` | `36 days` / `until Hokkaido 2027` |
| `2027-01-08T07:13` | `NEXT` Breakfast，`08:00`，`Starts in 47 min` |
| `2027-01-08T11:22` | `NOW` Otaru Canal，`10:30 - 12:00`，`Ends in 38 min` |
| `2027-01-08T14:26` | `NEXT` Sakaimachi Street，`15:00`，`Starts in 34 min` |
| `2027-01-10T09:24` | `NEXT` Toya → Hakodate，`10:17`，`Leave in 16 min` |
| `2027-01-08T21:30` | `Today complete`，`Tomorrow 09:00 Check out` |
| `2027-01-12T00:10` | `NOW` Bay area night walk，`23:15 - 00:20`，`Ends in 10 min` |
| `2027-01-12T19:31` | `Trip complete` |

然后重启设备，确认行程和手动标记仍在。在关闭 `CONFIG_TRAVEL_SAMPLE_IF_EMPTY` 的固件上执行 `travel clear` 后重启，确认显示 `No trip loaded`。

## 已知限制

- 时钟没有备用电池。断电后 Now 页面显示 `Clock not set`，直到 Wi-Fi 同步过一次时间。各天和活动仍可浏览。深度睡眠不会丢失时钟。
- 时区是按行程和按天设置的 UTC 偏移，不处理一天中途的夏令时切换。
- 不会自动推断 `missed`：时间已过的活动算作已完成，除非数据另有说明。
- 手动标记按位置保存，同步内容有变化的行程时会被清除。
- 通过 Setup 加载行程。可在行程界面将活动标记为完成或撤销该标记。
- ASCII 和内置 CJK 子集之外的文字显示为 `?`。
- 同步在写入 Flash 期间持有屏幕锁，因此同步时显示可能短暂停顿。

## 代码结构

| 文件 | 作用 |
| --- | --- |
| `main/travel_model.h` | 行程、天和活动的结构；上限 |
| `main/travel_time.c` | 公历日期、时间解析、格式化 |
| `main/travel_json.c` | `trip.json` 的解析与校验 |
| `main/travel_service.c` | 状态、当前/下一个/上一个活动、Now 判定 |
| `main/travel_nav.c` | 页面栈与按键处理 |
| `main/travel_sync.c` | 加载、同步、标记、分片接收；`travel_store_t` |
| `main/travel_text.c` | 把行程文字转换为屏幕字体可绘制的形式 |
| `main/travel_storage.c` | 基于 `travel` NVS 分区的 `travel_store_t` |
| `main/travel_app.c` | 行程归属、时钟、应用列表回调、串口命令 |
| `main/travel_ui.c` | LVGL 界面 |
| `main/travel_sample_trip.json` | 北海道示例行程，也内置在固件中 |
| `main/setup_portal.c`、`main/setup_page.html` | 设置页面的 Trip 区域及其 `/api/trip` 接口 |
| `tools/travel_push.py` | 通过 USB 串口发送 `trip.json` |
| `tests/test_travel.c` | 主机测试 |

## 下一步

加入 BLE 传输：一个 GATT 服务，其写特征把数据交给 `travel_rx_write()`，提交时调用 `travel_sync_trip()`；手机同时发送当前时间，使时钟不再依赖 Wi-Fi。目前 `sdkconfig.defaults` 中禁用了蓝牙，以便把内存留给 Wi-Fi 和 TLS，因此这一步要先做两者同时运行的内存预算。
