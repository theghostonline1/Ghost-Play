// DVD and Blu-ray from files and disc drives, and backing a disc up: disc.info, disc.drive, disc.places,
// disc.backup, disc.backupState, disc.backupCancel - worker-thread services (gp_disc.cpp).
#pragma once
#include <string>

struct cJSON;

std::string gp_disc_call(const std::string &name, const cJSON *args);

// The image standing in for a drive in a test run, else "".
std::string gp_disc_stand_in();
