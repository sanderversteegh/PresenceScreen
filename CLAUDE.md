# PresenceScreen

ESP32-S3 met een 4" 480x480 scherm (ESP32-4848S040, ST7701S, RGB-interface). Het scherm toont de
**kantoordagen** uit Google Agenda: afspraken waarvan de titel "PrimeConnect" bevat. Updates gaan via
**OTA vanuit GitHub Releases**.

- Repo: https://github.com/sanderversteegh/PresenceScreen (openbaar), branch `main`
- De gebruiker communiceert in het Nederlands. Code-commentaar en UI-teksten zijn ook Nederlands.

## Structuur

| Bestand | Rol |
|---|---|
| `main/main.cpp` | App-task (16 KB stack): instellingen → WiFi → tijd → loop (OTA-check elke 6 uur, agenda elke 15 min). Configuratie bovenin: `CALENDAR_MATCH`, `REFRESH_MINUTES`, `TIMEZONE`, `OTA_GITHUB_REPO`, `OTA_CHECK_HOURS` |
| `main/lcd.cpp` | ST7701-init via bit-banged 3-wire SPI (9-bit) + `esp_lcd` RGB-panel, framebuffer in PSRAM met bounce buffer. Init-sequence en pinnen komen uit de vendor-demo (Arduino_GFX `st7701_type1_init_operations`) |
| `main/board_config.h` | Alle pinnen en de schermresolutie |
| `main/ui.cpp` | LVGL 9 in **direct mode** op de framebuffer van het panel. Header met klok, maximaal 5 kaartjes, statusregel, versie rechtsonder |
| `main/calendar.cpp` | Haalt de geheime iCal-URL op (streaming parser met line-unfolding) en vouwt `RRULE` zelf uit (DAILY/WEEKLY/MONTHLY/YEARLY, INTERVAL, COUNT, UNTIL, BYDAY met ordinals), met `EXDATE` en `RECURRENCE-ID`-overrides. Horizon 90 dagen. Eén regel per dag |
| `main/net.cpp` | WiFi STA (reconnect), SNTP, scannen en eigen access point voor het portaal |
| `main/portal.cpp` | Instelportaal als WiFi niet lukt of er nog geen instellingen zijn: AP `PresenceScreen-XXXX` (WPA2, willekeurig wachtwoord op het scherm + QR-code), DNS die alles naar 192.168.4.1 stuurt (captive portal) en een formulier voor WiFi + agenda-URL. Na opslaan herstart; zonder bezoek na 10 min herstart om opnieuw te verbinden |
| `main/touch.cpp` | GT911 via I2C (SDA 19, SCL 45, adres 0x5D of 0x14, geen INT/RST, 100 kHz). Positie van het eerste punt; ook LVGL-invoer. Bij opstarten 3 s venster, 2 s vasthouden opent het instelportaal |
| `main/services.cpp` | Persoonlijke pagina: Buienradar (`gpsgadget.buienradar.nl/data/raintext`), IMAP `STATUS INBOX (UNSEEN)` over TLS (993), Nextcloud Talk (`/ocs/v2.php/apps/spreed/api/v4/room`, som van `unreadMessages`), Nextcloud Mail (interne API `/index.php/apps/mail/api/accounts` en `/api/mailboxes?accountId=N`, `unread` van map `INBOX`; header `OCS-APIRequest: true` nodig voor de CSRF-controle). Mail gaat via Nextcloud tenzij er een IMAP-server is ingevuld, Google Routes API (`computeRoutes`, TRAFFIC_AWARE; vertraging = `duration` - `staticDuration`) |
| `main/settings.cpp` | Instellingen in NVS (namespace `settings`). Een ingevulde `secrets.h` wordt alleen naar NVS geschreven als die veranderd is (hash in sleutel `sec`), zodat wijzigingen via het portaal blijven staan |
| `main/ota.cpp` | Leest `version.txt` uit `releases/latest`, vergelijkt semver en installeert `firmware.bin` met `esp_https_ota` (voortgang op het scherm). Rollback als WiFi faalt bij de eerste boot na een update |
| `partitions.csv` | nvs, otadata, phy_init, ota_0 (4 MB), ota_1 (4 MB) |
| `.github/workflows/release.yml` | Bij een tag `v*.*.*`: bouwen met `espressif/esp-idf-ci-action` (IDF v6.0.2) en een Release met `firmware.bin` + `version.txt` |

## Secrets (belangrijk)

- `main/secrets.h` staat in `.gitignore` en mag **nooit** in git. `main/secrets.example.h` is het sjabloon met placeholders (`JOUW_...`).
- Lokale build + USB-flash → de waarden gaan in NVS. OTA-builds (GitHub) bevatten geen secrets, want de repo en de `.bin` zijn openbaar.
- WiFi of de agenda-URL wijzigen kan via het instelportaal (verschijnt als WiFi niet lukt) of via een gewijzigde `secrets.h` + USB-flash.
- Controleer vóór elke commit dat er geen echte WiFi-gegevens of `private-...` iCal-URL in de gestagede bestanden zitten.

## Bouwen en flashen (Windows)

ESP-IDF v6.0.2, geïnstalleerd met EIM. `idf.py` werkt pas na het laden van het profiel:

```powershell
. C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1
idf.py build
idf.py flash monitor
```

- Poort in `.vscode/settings.json` (`idf.port`). De eerste LVGL-build duurt meer dan 10 minuten; draai lange builds op de achtergrond.
- Lokale builds zonder `version.txt` krijgen versie `0.0.0-local` en worden daarom bij de volgende OTA-check vervangen door de nieuwste release. Om tijdens het ontwikkelen je eigen build te houden: zet een lokale `version.txt` met bijv. `v99.0.0` (staat in `.gitignore`).
- Wijzigingen aan de partitietabel of bootloader vereisen een USB-flash; dat kan niet via OTA.

## Release maken

```
git tag -a v1.2.3 -m "..."
git push origin v1.2.3
```

Het pushen van een tag start een openbare release. Doe dit alleen als de gebruiker erom vraagt.

## Bekende keuzes en valkuilen

- **Google HTTPS:** `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_CROSS_SIGNED_VERIFY=y` is nodig. Zonder deze optie: "No matching trusted root certificate" (GTS Root R1 is kruisgetekend door de verwijderde GlobalSign Root CA).
- **sdkconfig** staat in git. Nieuwe opties ook in `sdkconfig.defaults` zetten. Die geldt alleen voor opties die nog niet in `sdkconfig` staan, dus bestaande opties direct in `sdkconfig` aanpassen.
- LVGL komt via de component manager (`main/idf_component.yml`, `dependencies.lock` staat in git). Montserrat-fonts 14/20/28 staan aan in de config; gebruik in LVGL 9.6 `lv_obj_set_scrollable()` in plaats van `lv_obj_remove_flag(..., SCROLLABLE)`.
- De app is ~1,4 MB. De OTA-slots zijn 4 MB.
- Scherm 's nachts uit (standaard 19:00–07:00, instelbaar in het portaal, NVS-sleutels `off`/`on` in minuten): backlight uit + zwart vlak op de LVGL top layer.
- **Persoonlijke pagina:** op een kantoordag (PrimeConnect-afspraak vandaag) opent aanraken van de agendapagina de persoonlijke pagina. De eerste aanraking legt de starttijd vast (NVS `wd_date`/`wd_start`); einde werkdag = start + 8:30, naar boven afgerond op een half uur. Knop "Agenda" gaat terug; om middernacht terug naar de agenda. Reistijd vanaf 30 min voor het einde, groene balk "Goedenavond" na het einde. Buienradar/mail/Talk elke 5 min, alleen als de pagina zichtbaar is.
- Instellingen voor de persoonlijke pagina (locaties, Google Maps API-sleutel, IMAP, Nextcloud) staan in NVS, via het portaal of optioneel via `secrets.h`. Wachtwoorden en sleutels worden nooit naar de portaalpagina teruggestuurd.
- `calendar_fetch` geeft events vanaf vandaag 00:00, dus de kantoordag van vandaag blijft tot middernacht in de lijst.
- Tijdzone staat vast op Europe/Amsterdam; `TZID` in iCal wordt als lokale tijd behandeld.
- Display: kleurvolgorde/spiegeling via `0x36` (MADCTL) in de init-tabel in `lcd.cpp`.
- Lokaal en niet in git: `4.0inch_ESP32-4848S040/` (demo's en datasheets van de fabrikant, met de originele Arduino-code als referentie), `Template/`, `Data.url`.
