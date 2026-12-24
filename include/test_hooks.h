#pragma once

/* Automated tests without an MCP client, from scripts: everything is off
 * unless its environment variable is set.
 *   SQLUX_PROF=file       cycle profile per address, driven by the guest
 *                         (see pc_profile.h); SQLUX_PROF_LIB="lo hi"
 *   SQLUX_DUMP=file       SIGUSR1 writes the QL screen memory to the file;
 *                         SQLUX_DUMPBASE = another start address
 *   SQLUX_KEYS=file       SIGUSR2 plays the lines "d <code>" / "u <code>" of
 *                         the file (keys down and up) and empties it
 *   SQLUX_MOUSE=script    "ms:dx,dy,buttons;..." moves the emulated mouse */

void test_hooks_open(void);
/* On the SDL thread, every 10 ms or less */
void test_hooks_poll(void);

/* The mouse that is mapped; buttons: 1 left, 2 right, 4 middle */
int host_mouse_mapped(void);
void host_mouse_move(int dx, int dy);
void host_mouse_buttons(int buttons);
