/*
 * Simulator VFS shim, force-included (-include) into firmware sources that use the uSD
 * card (art_cache.c, sd_config.c). It plays the part of ESP-IDF's VFS: paths under
 * SDCARD_MOUNT_POINT go to FatFs on the disk image, every other path to the host.
 *
 * Only the calls that take a path or a DIR need redirecting. fopen() returns a real
 * FILE (glibc fopencookie), so fread/fwrite/fseek/fclose and friends work unchanged.
 */
#pragma once

/* System headers first, so the macros below do not rewrite their declarations. */
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

FILE *sim_fopen(const char *path, const char *mode);
int sim_stat(const char *path, struct stat *st);
int sim_unlink(const char *path);
int sim_rename(const char *from, const char *to);
int sim_mkdir(const char *path, mode_t mode);
DIR *sim_opendir(const char *path);
struct dirent *sim_readdir(DIR *dir);
int sim_closedir(DIR *dir);

#define fopen(p, m)    sim_fopen(p, m)
#define stat(p, s)     sim_stat(p, s)
#define unlink(p)      sim_unlink(p)
#define remove(p)      sim_unlink(p)
#define rename(a, b)   sim_rename(a, b)
#define mkdir(p, m)    sim_mkdir(p, m)
#define opendir(p)     sim_opendir(p)
#define readdir(d)     sim_readdir(d)
#define closedir(d)    sim_closedir(d)
