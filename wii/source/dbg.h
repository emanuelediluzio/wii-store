#pragma once
/* Optional step log over UDP: start with the argument log=<ip> (wiiload) to enable it. */
void dbg_init(int argc, char **argv);
void dbg(const char *fmt, ...);
