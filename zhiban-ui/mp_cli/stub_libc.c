void __uClibc_main(void *m, int argc, char **argv, void *i, void *f, void *rf, void *se) {}
int read(int fd, void *buf, unsigned int count) { return 0; }
int write(int fd, const void *buf, unsigned int count) { return 0; }
int usleep(unsigned int usec) { return 0; }
unsigned int sleep(unsigned int sec) { return 0; }
void *signal(int sig, void *handler) { return 0; }
int strcmp(const char *a, const char *b) { return 0; }
int strncmp(const char *a, const char *b, unsigned int n) { return 0; }
unsigned int strlen(const char *s) { return 0; }
void *memset(void *s, int c, unsigned int n) { return s; }
int atoi(const char *s) { return 0; }
void _exit(int status) { while (1) {} }
