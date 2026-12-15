#include "misc/apps.h"
#include <string.h>

bool knit_app_name_from_executable(const char* path, char* output, size_t capacity) {
  if (!path || !output || !capacity) return false;
  const char* marker = strstr(path, ".app/Contents/MacOS/");
  if (!marker || !marker[strlen(".app/Contents/MacOS/")]) return false;
  const char* start = marker;
  while (start > path && start[-1] != '/') start--;
  size_t length = (size_t)(marker - start);
  if (!length || length >= capacity) return false;
  memcpy(output, start, length);
  output[length] = '\0';
  return true;
}
