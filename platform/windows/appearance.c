#include "index.h"

static void (*appearance_changed)(void);

int mxp_appearance(void) {
  DWORD light = 1, size = sizeof(light);
  LSTATUS status = RegGetValueW(HKEY_CURRENT_USER,
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
    RRF_RT_REG_DWORD, NULL, &light, &size);
  return status == ERROR_SUCCESS && light == 0 ? MX_APPEARANCE_DARK : MX_APPEARANCE_LIGHT;
}

void mxp_watch_appearance(void (*changed)(void)) { appearance_changed = changed; }
void mxp_set_appearance(int appearance) { (void)appearance; }

void mx_win_appearance_changed(void) { if (appearance_changed) appearance_changed(); }
