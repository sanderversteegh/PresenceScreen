#pragma once

#include <stdint.h>
#include <time.h>
#include <vector>

#include "calendar.h"

void ui_init(uint16_t *framebuffer);

// Statusregel onderaan (bijv. "Agenda ophalen...", foutmeldingen)
void ui_set_status(const char *text, bool error = false);

// Firmwareversie (klein, rechtsonder)
void ui_set_version(const char *version);

// Toont de lijst met kantoordagen
void ui_show_events(const std::vector<CalEvent> &events);

// Instelportaal: QR-code en uitleg om met het eigen WiFi-netwerk te verbinden
void ui_show_setup(const char *ap_ssid, const char *ap_pass, const char *address);

// Scherm zwart maken (bijv. 's nachts) of weer tonen
void ui_set_blank(bool blank);

// Tekent direct (handig vóór een blokkerende actie zoals HTTP)
void ui_refresh_now();

// Draait de LVGL loop gedurende `ms` milliseconden (en werkt de klok bij)
void ui_run_for(uint32_t ms);
