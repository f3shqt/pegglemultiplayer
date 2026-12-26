// See chaos_pictures.cpp.
#pragma once
#include <string>

namespace chaos_pictures {
bool Start(void* app, const std::string& local, const std::string& sharp);     // after the bench has made its application
void* LevelPicture(const std::string& name);        // its background
bool Take(const std::string& file, void* board, void (*over)(void* graphics), int frames);     // 1440 x 1080
}
