#pragma once

// Kopieer dit bestand naar secrets.h en vul je eigen gegevens in.
// secrets.h staat in .gitignore en komt dus niet in git.

#define WIFI_SSID        "JOUW_WIFI_NAAM"
#define WIFI_PASSWORD    "JOUW_WIFI_WACHTWOORD"

// Google Agenda -> Instellingen -> (jouw agenda) -> "Agenda integreren"
// -> "Geheim adres in iCal-indeling"
#define CALENDAR_ICS_URL "https://calendar.google.com/calendar/ical/JOUW_ADRES/private-JOUW_SLEUTEL/basic.ics"

// --- Persoonlijke pagina (optioneel, leeg laten = niet tonen) ---
// Locaties als "breedtegraad,lengtegraad" (rechtsklik in Google Maps om ze te kopiëren)
#define WORK_LOCATION          ""
#define HOME_LOCATION          ""
// Google Maps API-sleutel met de Routes API aan (reistijd met files)
#define GOOGLE_MAPS_API_KEY    ""
// Mail: IMAP over TLS
#define IMAP_HOST              ""
#define IMAP_PORT              993
#define IMAP_USER              ""
#define IMAP_PASSWORD          ""
// Nextcloud Talk: maak een app-wachtwoord aan bij Instellingen -> Beveiliging
#define NEXTCLOUD_URL          ""
#define NEXTCLOUD_USER         ""
#define NEXTCLOUD_APP_PASSWORD ""
