/* Party Board's port/main.h (aurora / SDL side): nothing of it exists in our build; empty so its includers compile. */
#ifndef PORT_MAIN_H
#define PORT_MAIN_H
#include <stdbool.h>
#define SUPPORTS_PROCESS_RESTART FALSE
extern bool PartyBoard_IsRunning, PartyBoard_IsShuttingDown, PartyBoard_IsGameLaunched, PartyBoard_RestartRequested;
#endif
