#pragma once
#include <stdint.h>
#include "nvs.h"
#include "WString.h"

class Preferences {
    nvs_handle_t _h = 0;
    bool _ro = false;
public:
    bool begin(const char *ns, bool ro = false);
    void end(void);
    String getString(const char *key, const String &def = String());
    size_t putString(const char *key, const String &v);
    bool getBool(const char *key, bool def = false);
    size_t putBool(const char *key, bool v);
    uint8_t getUChar(const char *key, uint8_t def = 0);
    size_t putUChar(const char *key, uint8_t v);
    uint32_t getULong(const char *key, uint32_t def = 0);
    size_t putULong(const char *key, uint32_t v);
    float getFloat(const char *key, float def = 0.0f);
    size_t putFloat(const char *key, float v);
    bool remove(const char *key);
};
