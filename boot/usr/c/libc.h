#ifndef QK_LIBC_H
#define QK_LIBC_H

/* QK 0.2 第五批：用户态最小 libc，只够写程序用，不追求标准库完整 */
typedef unsigned long size_t;
typedef signed char int8_t;
typedef short int16_t;

long sys_write(int fd, const void *buf, size_t len);
long sys_read(int fd, void *buf, size_t len);
long sys_open(const char *path, int flags);
long sys_close(int fd);
long sys_unlink(const char *path);
long sys_pipe(int fds[2]);
void *sys_shm(int key, int pages);
long sys_spawn(const char *path, int inherit_fd);
long sys_sendfd(int pipe_fd, int fd);
long sys_recvfd(int pipe_fd);
long sys_register(const char *name, int fd);
long sys_connect(const char *name);
long sys_set_nonblock(int fd, int on);
void sys_sleep(int ms);
long sys_surface(int w, int h);
long sys_screen_map(void *info);
long sys_screen_release(void);
long sys_fs_list(char *buf, int max);
long sys_fs_read(const char *name, char *buf, int len);
long sys_fs_stat(const char *name);

int printf(const char *fmt, ...);
int puts(const char *s);
int putchar(int c);

void *malloc(size_t n);
void free(void *p);

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
char *strcpy(char *d, const char *s);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);

#endif
