<p align="right">
  <a href="travel.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# FoloTravel Itinerary

FoloTravel turns AI Passport into a pocket travel companion. This first module
is the itinerary: it answers "what am I doing next?" at a glance, from a trip
stored on the device. It needs no phone, Wi-Fi, or Bluetooth once a trip is
loaded. Weather, live transport status, currency, phone sync over BLE, and AI
help are planned and are not part of this module; the
[architecture](#architecture) leaves a place for each.

## Screens and keys

The device starts on the **Now** screen (`CONFIG_TRAVEL_OPEN_AT_BOOT`). It is
also the **Travel** entry in the [Apps tray](home-screen.md#screen-and-keys).
When no Wi-Fi is saved, first-time Setup still opens first.

| Screen | Shows |
| --- | --- |
| Now | Local time and date in the status bar, then one of: `NOW` (activity in progress, time range, `Ends in`), `NEXT` (start time, `Leave in` / `Leave now` or `Starts in`), `Today complete`, `No plans today`, `<N> days` / `until <trip>`, `Trip complete`, `Clock not set`, or `No trip loaded` |
| Menu | `Today`, `Tomorrow`, `Trip`, `Bookings` |
| Today / Tomorrow / any day | Time and title in each row, with a coloured activity type bar. Finished activities are grey with a tick, active ones are green, cancelled and missed ones are struck through, and changed ones carry a warning sign |
| Details | Title, time or `No fixed time`, and status when applicable. `Leave by` gives the latest time to leave. `Where` uses the location name or address. Transport can show `Route` and `Service` with the platform. `Booking` shows the booking or reservation reference. `Notes` appears when available |
| Trip | One row per day with its date and primary location, for example `JAN 9  Toyako` |
| Bookings | Date and title of each activity with a booking or reservation reference |

| Where | `UP` | `DOWN` | `OK` click | `OK` hold | `UP` hold |
| --- | --- | --- | --- | --- | --- |
| Now | Today | Details of the activity shown | Menu | Apps tray | - |
| Menu | Previous row | Next row | Open | Now | Now |
| Trip, a day, Bookings | Previous row | Next row | Open | Back one screen | Now |
| Details | Scroll up | Scroll down | Mark done / undo | Back one screen | Now |

Use `travel status` in the [USB serial console](#over-usb) for trip, sync, storage, and clock information.

Lists stop at the first and last row. An activity type is drawn as a coloured
badge with a short word (`RAIL`, `FLY`, `STAY`, `EAT`, `SEE`, `SHOP`, `WALK`,
`BUS`, `RIDE`, `EVENT`, `FREE`, `PLAN`), because the built-in fonts have no
transport or food symbols. An arrow in a title such as `Toya → Hakodate` is
drawn with the font's arrow symbol. Text the fonts cannot draw is shown in
plain ASCII where possible (`Zürich` becomes `Zurich`) and as `?` otherwise;
the built-in CJK subset covers about 1,000 common characters and kana.

The screen sleeps and the board deep-sleeps as described for the
[home screen](home-screen.md#screen-and-keys). After a deep-sleep wake the
device is back on Now in about 2 to 3 seconds.

## Architecture

```text
        travel_ui            LVGL screens (firmware only)
            │
            ▼
        travel_nav           which screen, which row, key handling
            │
            ▼
      travel_service         Now/Next engine, status, lookups
        │         │
        ▼         ▼
  travel_time   travel_sync ──► travel_store_t (ItineraryStorage)
        │         │                   └─ travel_storage.c: NVS partition "travel"
        ▼         ▼
       travel_model  ◄── travel_json (parse + validate trip.json)
```

`travel_app.c` joins these to the firmware: it owns the loaded trip, supplies
the clock, and registers the app and the serial commands. Everything except
`travel_ui.c`, `travel_app.c`, and `travel_storage.c` is plain C with no
ESP-IDF or LVGL dependency and runs in host tests.

Planned shape once the other modules exist. Each new module sits beside the
itinerary and reads it; none of them writes into it:

```text
                Phone Companion
                      │
                     BLE
                      │
                      ▼
                Sync Service            travel_sync: receive, validate, save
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

| Future module | What is already in place |
| --- | --- |
| BLE sync | `travel_rx_*` collects the document in pieces from any transport; `travel_sync_trip` validates, saves, and reloads. A BLE service only has to call them |
| Weather | Activities carry `latitude`, `longitude`, `city`, `location_name`, and a start instant |
| Live transport | Activities carry `operator`, `service_name`, `service_number`, `origin`, `destination`, `platform`, scheduled times, and a reservation reference. Live data would use a separate table keyed by activity so the original scheduled values stay available |
| Currency | The trip carries `home_currency` and `destination_currency`; no currency is hard-coded in the UI |
| Status from the phone | A record may carry `status`; `changed`, `cancelled`, and `missed` are already drawn |

## Data model

A trip is one JSON document, at most 24 KB
([sample](../main/travel_sample_trip.json)):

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

| Level | Field | Notes |
| --- | --- | --- |
| root | `schema_version` | Required and must be `1`. A newer version is refused |
| trip | `id`, `name`, `start_date`, `end_date` | Required |
| trip | `timezone`, `utc_offset_minutes` | The offset is required unless the timezone is one of the built-in zones without daylight saving (for example `Asia/Tokyo`) |
| trip | `home_currency`, `destination_currency` | Optional |
| day | `date` | Required, unique |
| day | `primary_location`, `locations` | Optional. `locations` lists several places for one day |
| day | `utc_offset_minutes` | Optional: a day in another timezone |
| activity | `title`, `location_name`, `type` | At least one of them |
| activity | `type` | `transport`, `hotel`, `sightseeing`, `food`, `shopping`, `flight`, `train`, `bus`, `walking`, `event`, `free_time`, `other`. An unknown type is shown as `other` |
| activity | `start_time`, `end_time`, `leave_by` | `HH:MM`, or `YYYY-MM-DDTHH:MM`. Hours `24` to `47` mean after midnight on the same itinerary day. An end time earlier than the start is taken as the next day. No `start_time` means unscheduled |
| activity | `departure_time`, `scheduled_departure`, `scheduled_arrival` | Timetable times; they also set the start and end when those are absent |
| activity | `status` | `completed`, `missed`, `cancelled`, or `changed`. `upcoming` and `active` are always calculated |
| activity | `address`, `city`, `notes`, `booking_reference`, `reservation_reference`, `transport_type`, `operator`, `service_name`, `service_number`, `origin`, `destination`, `platform`, `latitude`, `longitude`, `id` | Optional |

Unknown fields are ignored, so a newer companion can send more without
breaking this firmware. Malformed JSON, a wrong version, an invalid date or
time, duplicate dates, or a trip over the device limits (21 days, 96
activities, 8 KB of text) is rejected with a reason, and the trip already on
the device stays in place.

In memory the trip is parsed once into fixed structures
(`main/travel_model.h`): every string is stored once in a text pool, and each
activity is a 52-byte record of offsets and minute values. The whole trip is
about 14 KB of static RAM, with no heap use after loading. Days are sorted by
date and activities by start time during load.

## Now/Next selection

All comparisons use absolute time, never clock strings. Each activity time is
stored as minutes from 00:00 of its day and converted with that day's UTC
offset; the current instant comes in as UTC minutes. `travel_now()` in
`main/travel_service.c` then decides:

1. Without a trip, Now shows `No trip loaded`. With a trip but no clock,
   it shows `Clock not set`.
2. **In progress**: an activity whose start has passed and whose end has not.
   With overlaps the one that started last wins, then the one ending first. A
   `free_time` block is shown only when nothing else is running.
3. **Next**: the earliest activity still to start, anywhere in the trip.
   Cancelled, missed, finished, and `free_time` entries are skipped.
4. If the next activity belongs to today or to an earlier itinerary day after
   midnight, Now shows it with one countdown. When `leave_by` is set, it shows
   `Leave in` or `Leave now`. Otherwise it shows `Starts in`.
5. If the next activity is on a later day, Now shows `Today complete` when
   today had activities or `No plans today` on a rest day. Both show the next
   activity's date, time if available, and title. Before the first activity,
   Now shows the number of days and `until <trip>`.
6. With no activity in progress or left to start, Now shows `Trip complete`.

| Case | Behaviour |
| --- | --- |
| No end time | Runs for one hour (hotel check-in or check-out: 15 minutes), or until the next activity starts |
| Spans midnight | Stays the current activity after midnight |
| Departs after midnight | Listed under its itinerary day and still announced as next after midnight |
| Timezone change | Each day has its own offset; the clock on the Now screen follows the current day |
| Marked done by hand | Counts as completed at once; the mark is stored apart from the trip data |
| `leave_by` | `Leave in` turns orange with 10 minutes or less to go. At the leave-by time it changes to `Leave now`. Details shows the time under `Leave by` |
| Dates in the past or future | The Trip list lets you browse every itinerary day |

Status is calculated on the device: `upcoming`, `active`, and `completed` from
the clock, `completed` also from a hand mark, and `cancelled`, `missed`, and
`changed` from the data. Nothing ever rewrites a scheduled time.

## Persistent storage

The accepted `trip.json` is stored byte for byte in its own 64 KB NVS
partition named `travel` (see `partitions.csv`), together with the time of the
last sync and the hand marks. The 24 KB default NVS partition is too small for
it and stays reserved for Wi-Fi and Spotify settings. NVS writes the new copy
before it drops the old one, so a power cut during a sync leaves either the
old trip or the new one.

At start-up `travel_app_init()` reads and parses the trip before the display
starts; nothing waits for the network. A sync parses the new document first
and saves it only when it is valid. If it is rejected, or if saving fails, the
previous trip is read back from storage. Hand marks are kept when the same
trip is synced again and cleared when its content changes.

The UI reaches storage only through `travel_store_t` in `main/travel_sync.h`,
the `ItineraryStorage` interface. Flashing with `idf.py flash` keeps the
partition. The merged image written at `0x0` may reset the default NVS (see
[flashing and stored data](development/engineering/firmware-layout.md#flashing-and-stored-data));
the image is about 2 MB and ends well before the `travel` partition at
`0x7F0000`, so it does not write there, but this has not been checked on a
device.

## Loading a trip

Until the phone companion exists, a trip arrives from the setup web page or
over the USB serial console. Both end in the same validate, save, and reload
step. With `CONFIG_TRAVEL_SAMPLE_IF_EMPTY` (the default), a device without a
trip loads the Hokkaido sample on its first start.

### From a phone or computer browser

1. Open [Setup](home-screen.md#setup-from-a-phone) on the board (`OK` on the
   home screen) and open the setup page it shows, on the hotspot or on your
   home Wi-Fi.
2. In the **Trip** section, choose a `trip.json` file or paste one into the
   box. **Load the board's trip into the box** fetches the trip that is on the
   board, so a small change is edit, then send.
3. Press **Send trip to the board**. The page shows `Trip accepted: ...` or
   `Trip rejected: ...` with the reason, and the Setup screen shows
   `Trip updated`. A rejected trip leaves the one on the board unchanged.
4. Press `OK` on the board to close Setup.

The page checks that the text is valid JSON and within the 24 KB limit before
sending it. Like the Wi-Fi and Spotify forms, the trip endpoints (`GET` and
`POST /api/trip`) work only while Setup is open and need the page's session
token, so nothing on the network can change the trip unattended. The page is
plain HTTP on the local network, as the rest of the setup page is.

### Over USB

```bash
python tools/travel_push.py <PORT> main/travel_sample_trip.json
```

| Command | Effect |
| --- | --- |
| `travel` or `travel status` | Loaded trip, storage use, last sync, clock, and what is next |
| `travel sample` | Load the built-in sample trip |
| `travel clear` | Forget the trip |
| `travel now 2027-01-08T14:26` | Pretend it is this time, in the trip's local time. The simulated clock keeps running, and an amber dot is shown in the status bar |
| `travel now real` | Return to the real clock |
| `travel begin <bytes>`, `travel data <base64>`, `travel commit`, `travel abort` | Send a document in pieces; `tools/travel_push.py` uses these |

## Build, flash, and test

```bash
./tools/validate.sh --static     # repository checks and host tests
./tools/validate.sh --firmware   # ESP-IDF 5.5.3 build and merged-image check
idf.py -p <PORT> flash monitor   # keeps stored settings and the trip
```

See [build and test](development/engineering/build-and-test.md) for the
toolchain. The partition table changed, so a device that ran an earlier build
needs one flash that includes the new table; `idf.py flash` and the merged
image both write it.

`tests/test_travel.c` covers date arithmetic, parsing and validation, the
Now/Next engine at fixed instants of the sample trip, the edge cases above,
navigation, and the sync flow against a RAM store, including rejected data
and a failing store.

On the device, with the sample trip and `travel now`:

| Simulated time | Expected Now screen |
| --- | --- |
| `2026-12-01T09:00` | `36 days` / `until Hokkaido 2027` |
| `2027-01-08T07:13` | `NEXT` Breakfast, `08:00`, `Starts in 47 min` |
| `2027-01-08T11:22` | `NOW` Otaru Canal, `10:30 - 12:00`, `Ends in 38 min` |
| `2027-01-08T14:26` | `NEXT` Sakaimachi Street, `15:00`, `Starts in 34 min` |
| `2027-01-10T09:24` | `NEXT` Toya → Hakodate, `10:17`, `Leave in 16 min` |
| `2027-01-08T21:30` | `Today complete`, `Tomorrow 09:00 Check out` |
| `2027-01-12T00:10` | `NOW` Bay area night walk, `23:15 - 00:20`, `Ends in 10 min` |
| `2027-01-12T19:31` | `Trip complete` |

Then restart the device and check that the trip and a hand mark are still
there, and that `travel clear` followed by a restart with
`CONFIG_TRAVEL_SAMPLE_IF_EMPTY` disabled shows `No trip loaded`.

## Known limitations

- The clock has no backup battery. After a power loss the Now screen shows
  `Clock not set` until Wi-Fi has synced the time once; the days and
  activities stay browsable. Deep sleep keeps the clock.
- Timezones are UTC offsets per trip and per day. A daylight-saving change in
  the middle of a day is not modelled.
- `missed` is never inferred: an activity whose time has passed counts as
  completed unless the data says otherwise.
- Hand marks are stored by position and are cleared when a changed trip is
  synced.
- Use Setup to load a trip. The itinerary screens support marking an activity done or undoing that mark.
- Text outside ASCII and the built-in CJK subset is shown as `?`.
- A sync holds the screen lock while it writes to flash, so the display can
  pause for a moment during a sync.

## Code map

| File | Role |
| --- | --- |
| `main/travel_model.h` | Trip, day, and activity structures; limits |
| `main/travel_time.c` | Civil dates, time parsing, formatting |
| `main/travel_json.c` | `trip.json` parsing and validation |
| `main/travel_service.c` | Status, current/next/previous activity, the Now decision |
| `main/travel_nav.c` | Screen stack and key handling |
| `main/travel_sync.c` | Load, sync, marks, chunked receive; `travel_store_t` |
| `main/travel_text.c` | Makes trip text drawable with the screen fonts |
| `main/travel_storage.c` | `travel_store_t` on the `travel` NVS partition |
| `main/travel_app.c` | Trip ownership, clock, Apps-tray hooks, serial commands |
| `main/travel_ui.c` | LVGL screens |
| `main/travel_sample_trip.json` | Sample Hokkaido trip, also built into the firmware |
| `main/setup_portal.c`, `main/setup_page.html` | Trip section of the setup page and its `/api/trip` endpoints |
| `tools/travel_push.py` | Sends a `trip.json` over USB serial |
| `tests/test_travel.c` | Host tests |

## Next step

Add the BLE transport: a GATT service whose write characteristic feeds
`travel_rx_write()` and whose commit calls `travel_sync_trip()`, with the
phone also sending the current time so the clock no longer depends on Wi-Fi.
Bluetooth is disabled in `sdkconfig.defaults` today to leave memory for Wi-Fi
and TLS, so that step starts with a memory budget for running both.
