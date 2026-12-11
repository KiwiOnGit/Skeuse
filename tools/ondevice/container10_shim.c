/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* libSkeuSEContainer10.dylib: iOS 6 has no containermanagerd, so iOS 10 daemons' system containers
 * become /private/var/skeuse/containers/<identifier> (own data, never iOS 6's). */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>

#define BASE "/private/var/skeuse/containers"
#define DYLD_INTERPOSE(_r, _e) \
    __attribute__((used)) static struct { const void *r; const void *e; } _interpose_##_e \
    __attribute__((section("__DATA,__interpose"))) = { (const void *)&_r, (const void *)&_e };

extern char *container_system_path_for_identifier(const char *identifier, uint64_t *error_out);
extern char *container_system_group_path_for_identifier(void *reserved, const char *group_id, uint64_t *error_out);

static char *path_for(const char *id, uint64_t *err) {
    char p[256];
    int lf = open("/private/var/tmp/skeuse_container10.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (lf >= 0) { dprintf(lf, "pid %d: container path for '%s'\n", getpid(), id ? id : "(null)"); close(lf); }
    if (!id || !*id || strchr(id, '/') || strstr(id, "..")) { if (err) *err = 0; return NULL; }
    mkdir("/private/var/skeuse", 0755);
    mkdir(BASE, 0755);
    snprintf(p, sizeof p, "%s/%s", BASE, id);
    mkdir(p, 0755);
    char lib[300];
    snprintf(lib, sizeof lib, "%s/Library", p);
    mkdir(lib, 0755);
    if (err) *err = 1;  /* container_error_none */
    return strdup(p);
}

static char *my_container_system_path_for_identifier(const char *identifier, uint64_t *error_out) {
    return path_for(identifier, error_out);
}
DYLD_INTERPOSE(my_container_system_path_for_identifier, container_system_path_for_identifier)

static char *my_container_system_group_path_for_identifier(void *reserved, const char *group_id, uint64_t *error_out) {
    (void)reserved;
    return path_for(group_id, error_out);
}
DYLD_INTERPOSE(my_container_system_group_path_for_identifier, container_system_group_path_for_identifier)
