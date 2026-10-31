// DVD and Blu-ray from files (folders and .iso): disc.info, a worker-thread service (gp_disc.cpp).
#pragma once
#include <string>

struct cJSON;

std::string gp_disc_call(const std::string &name, const cJSON *args);
