// Disc drives: what is in one and copying a disc whole to an image file (gp_drive.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GP_DRIVE_PATH 32

typedef struct gp_drive_info {
    int      media;       // a disc is in and readable
    int      busy;        // the drive is still spinning the disc up
    int      game;        // a PlayStation game disc
    uint32_t sectors;     // 2048-byte sectors
    int      profile;     // the disc's MMC profile: 0x10 DVD-ROM, 0x40 BD-ROM, 0xff00 and up game discs; -1 unknown
    int      aacs;        // 1 the drive says the disc uses AACS, 0 it does not, -1 unknown
    int      uhd;         // a 4K Ultra HD Blu-ray (disc type BDU; PS5 game discs are BDU too)
    char     model[48];   // the drive's vendor, product and firmware
    char     error[160];  // why there is no disc to read
} gp_drive_info;

// The cd(4) nodes that exist, /dev/cd0 (the PS5's own drive) first. Returns how many.
int gp_drive_list(char devs[][GP_DRIVE_PATH], int max);

// Called when a drive node can't be opened for lack of permission; 0 once it may be retried.
void gp_drive_set_unlock(int (*unlock)(void));

// What is in the drive. 0 when it answered (info->media says whether a disc is in), -1 when it can't be opened.
int gp_drive_probe(const char *dev, gp_drive_info *info);

// Whether the folder of out can take a file of total bytes, need of them still to write. 0 yes; -1 with why.
int gp_drive_room(const char *out, uint64_t need, uint64_t total, char *why, size_t why_size);

// Progress of a copy: bytes done of total, sectors left as zeros. Nonzero stops the copy.
typedef int (*gp_drive_progress)(void *ctx, uint64_t done, uint64_t total, uint32_t bad);

// Copies every sector of the disc in dev to out, through out.part (continued if one is there), renamed when
// complete. 0 done, 1 stopped by progress, -1 failed with the reason in why.
int gp_drive_copy(const char *dev, const char *out, gp_drive_progress progress, void *ctx, char *why, size_t why_size);

#ifdef __cplusplus
}
#endif
