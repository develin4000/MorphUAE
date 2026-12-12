/*
 * The demos' main loop (demo.h): opens the renderer, lets the demo set up,
 * then draws frames until the user quits (or the demo sets demo_done).
 */
#include "demo.h"

int demo_done;

int main(void) {
	char title[64];
	int frame = 0, i = 0, j;
	const char *parts[3];

	parts[0] = demo_name;
	parts[1] = " - ";
	parts[2] = r_library;
	for (j = 0; j < 3; j++) {
		const char *p = parts[j];
		while (*p && i < (int) sizeof(title) - 1)
			title[i++] = *p++;
	}
	title[i] = 0;

	if (!r_open(title))
		return RETURN_FAIL;
	if (demo_setup()) {
		printf("%s (%s): running; close the window, press Esc or Ctrl-C to quit\n", demo_name, r_library);
		while (!demo_done && r_running()) {
			demo_draw(frame);
			demo_fps(++frame);
		}
	}
	r_close();
	return RETURN_OK;
}
