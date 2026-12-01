#pragma once

#include <time.h>
#include <string>
#include <vector>

struct CalEvent
{
    time_t start;
    time_t end;
    bool all_day;
    std::string title;
};

struct CalResult
{
    bool ok = false;
    std::string error;
    std::vector<CalEvent> events; // toekomstige events, gesorteerd, max. 1 per dag
    int recurring_series = 0;     // aantal herhalende reeksen (RRULE) dat is uitgevouwen
};

// Haalt een iCal (.ics) feed op en geeft de events vanaf vandaag (00:00) terug waarvan
// de titel `match` bevat (hoofdletterongevoelig).
CalResult calendar_fetch(const char *url, const char *match);
