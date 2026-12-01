#pragma once

#include <stdint.h>
#include <time.h>
#include <vector>

#include "calendar.h"
#include "services.h"

void ui_init(uint16_t *framebuffer);

// Statusregel onderaan (bijv. "Agenda ophalen...", foutmeldingen)
void ui_set_status(const char *text, bool error = false);

// Firmwareversie (klein, rechtsonder)
void ui_set_version(const char *version);

// Toont de lijst met kantoordagen
void ui_show_events(const std::vector<CalEvent> &events);

// Instelportaal: QR-code en uitleg om met het eigen WiFi-netwerk te verbinden
void ui_show_setup(const char *ap_ssid, const char *ap_pass, const char *address);

// Persoonlijke pagina
// Zet touch aan: aanraken van de agendapagina roept `on_agenda_tap` aan,
// de knop "Agenda" op de persoonlijke pagina roept `on_back` aan.
void ui_enable_touch(void (*on_agenda_tap)(), void (*on_back)());
void ui_show_personal(bool show);
void ui_set_workday(int start_min, int end_min);
void ui_set_rain(const RainInfo &r, const std::string &summary);
void ui_set_mail(const CountInfo &c);
void ui_set_talk(const CountInfo &c);
void ui_set_route(const char *value, const char *sub, bool warn);
void ui_set_evening(bool show);

// Scherm zwart maken (bijv. 's nachts) of weer tonen
void ui_set_blank(bool blank);

// Tekent direct (handig vóór een blokkerende actie zoals HTTP)
void ui_refresh_now();

// Draait de LVGL loop gedurende `ms` milliseconden (en werkt de klok bij)
void ui_run_for(uint32_t ms);
