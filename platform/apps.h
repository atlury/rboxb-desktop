#pragma once
// Order is part of the desktop protocol. The Blood build reads this same table.
#define RBD_APPS(X) \
    X(TRACKER,"Tracker") \
    X(EDIT,"StyledEdit") \
    X(TERM,"Terminal") \
    X(CALC,"DeskCalc") \
    X(CLOCK,"Clock") \
    X(CALENDAR,"Calendar") \
    X(ACTIVITY,"Activity") \
    X(TASKS,"Tasks") \
    X(POWER,"Power") \
    X(DOCTOR,"Doctor") \
    X(PREFS,"Preferences") \
    X(KEYMAP,"Keymap") \
    X(FONTBOOK,"FontBook") \
    X(NOTES,"Notes") \
    X(PEOPLE,"People") \
    X(DIFF,"Diff") \
    X(HEX,"HexView") \
    X(EXPANDER,"Expander") \
    X(VIEWER,"Viewer") \
    X(SCREENSHOT,"Screenshot") \
    X(MEDIA,"Media") \
    X(AGENTS,"AgentScreens") \
    X(TODO,"To-Do") \
    X(UPDATES,"Updates") \
    X(LOGS,"Logs") \
    X(DRIVE,"Drive Setup") \
    X(DISK,"Disk Usage")
#define RBD_ID(key,title) APP_##key,
enum { APP_NONE, RBD_APPS(RBD_ID) APP_END };
#undef RBD_ID
