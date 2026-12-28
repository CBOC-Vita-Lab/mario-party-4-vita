/* Screens call PORT_TEST_NOTE every frame in which they read input, so that a pad script can wait for the screen itself
 * ("wait_state KEY VAL", port/runtime/pad_script.c) instead of a number of frames. Host test build only; nothing elsewhere. */
#ifndef PORT_TEST_NOTE_H
#define PORT_TEST_NOTE_H
#ifdef TARGET_HOST
void host_test_note(const char *key, int val);
#define PORT_TEST_NOTE(key, val) host_test_note(key, val)
#else
#define PORT_TEST_NOTE(key, val) ((void)0)
#endif
#endif
