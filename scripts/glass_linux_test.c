#define _POSIX_C_SOURCE 200809L
#include "glass_linux.c"
#undef NDEBUG
#include <assert.h>

static void check_x11_rules(void) {
    assert(!glass_x11_state_hidden(XCB_MAP_STATE_VIEWABLE, false, 0, false));
    assert(!glass_x11_state_hidden(XCB_MAP_STATE_VIEWABLE, true, 1, false));
    assert(glass_x11_state_hidden(XCB_MAP_STATE_UNMAPPED, true, 1, false));
    assert(glass_x11_state_hidden(XCB_MAP_STATE_UNVIEWABLE, true, 1, false));
    assert(glass_x11_state_hidden(XCB_MAP_STATE_VIEWABLE, true, GLASS_WM_ICONIC, false));
    assert(glass_x11_state_hidden(XCB_MAP_STATE_VIEWABLE, true, GLASS_WM_WITHDRAWN, false));
    assert(glass_x11_state_hidden(XCB_MAP_STATE_VIEWABLE, true, 1, true));
    xcb_atom_t atoms[3] = { 10, 20, 30 };
    assert(glass_atoms_contain(atoms, 3, 20));
    assert(!glass_atoms_contain(atoms, 3, 99));
    assert(!glass_atoms_contain(atoms, 3, XCB_ATOM_NONE));
}

static void check_wayland_stays_visible(void) {
    setenv("WAYLAND_DISPLAY", "wayland-test", 1);
    setenv("DISPLAY", ":99", 1);
    bym_glass_settle();
    assert(bym_glass_seen() == 1);
}

int main(void) {
    check_x11_rules();
    check_wayland_stays_visible();
    return 0;
}
