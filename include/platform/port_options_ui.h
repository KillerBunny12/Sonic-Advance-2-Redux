#ifndef GUARD_PORT_OPTIONS_UI_H
#define GUARD_PORT_OPTIONS_UI_H

// PC port only: the OPTIONS screen, drawn into the game picture (src/platform/pret_sdl/port_options_ui.c).
// Every frame the page is up: Port_OpUiBegin, a Port_OpUiTab per tab, a Port_OpUiRow per row, then Port_OpUiEnd.
void Port_OpUiBegin(int ntabs, int curTab);
void Port_OpUiTab(int i, const char *name);
// value: NULL = the row has none, "" or "-" = unbound key; capture: 1 waiting for a key, 2 for a pad button
void Port_OpUiRow(const char *label, const char *value, int arrows, int capture, int captureOn);
// keepPopups: one of the game's own menus may be open over the page; its pixels are kept
void Port_OpUiEnd(int cursor, const char *help, int keepPopups);
int Port_OpUiActive(void);
void Port_OpUiCompose(unsigned short *frame);

#endif // GUARD_PORT_OPTIONS_UI_H
