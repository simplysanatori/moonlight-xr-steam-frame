// The launcher replaces close() (moonlight-qt app/masterhook.c) and Qt calls it in its SIGCHLD handler. Here a timer's handler
// closes while main closes: it must not deadlock (run_tests.sh builds this with the launcher's masterhook.c). GPLv3.
#include <signal.h>
#include <stdio.h>
#include <sys/time.h>
#include <unistd.h>
#include <time.h>
static volatile unsigned long n, h; static int which = -1;
static void on(int s) { (void)s; h++; close(which); }
int main(void) {
    struct sigaction sa = { .sa_handler = on, .sa_flags = SA_RESTART }; sigaction(SIGALRM, &sa, 0);
    struct itimerval it = { { 0, 37 }, { 0, 37 } }; setitimer(ITIMER_REAL, &it, 0);
    time_t e = time(0) + 3; while (time(0) < e) { for (int i = 0; i < 1000; i++) { close(-1); n++; } }
    it.it_value.tv_usec = it.it_interval.tv_usec = 0; setitimer(ITIMER_REAL, &it, 0);
    printf("done: %lu closes, %lu in the handler\n", n, h); return 0; }
