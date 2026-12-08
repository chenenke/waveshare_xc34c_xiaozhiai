#include "Preferences.h"
#include <stdlib.h>

bool Preferences::begin(const char *ns, bool ro)
{
    if (_h) nvs_close(_h);
    _h = 0;
    _ro = ro;
    return nvs_open(ns, ro ? NVS_READONLY : NVS_READWRITE, &_h) == ESP_OK;
}

void Preferences::end(void)
{
    if (_h) { nvs_close(_h); _h = 0; }
}

String Preferences::getString(const char *key, const String &def)
{
    if (!_h) return def;
    size_t n = 0;
    if (nvs_get_str(_h, key, nullptr, &n) != ESP_OK || !n) return def;
    char *buf = (char *)malloc(n);
    if (!buf) return def;
    if (nvs_get_str(_h, key, buf, &n) != ESP_OK) { free(buf); return def; }
    String s(buf);
    free(buf);
    return s;
}

size_t Preferences::putString(const char *key, const String &v)
{
    if (!_h || _ro || nvs_set_str(_h, key, v.c_str()) != ESP_OK) return 0;
    nvs_commit(_h);
    return v.length();
}

bool Preferences::getBool(const char *key, bool def)
{
    uint8_t v = def ? 1 : 0;
    if (_h) nvs_get_u8(_h, key, &v);
    return v != 0;
}

size_t Preferences::putBool(const char *key, bool v)
{
    return putUChar(key, v ? 1 : 0);
}

uint8_t Preferences::getUChar(const char *key, uint8_t def)
{
    uint8_t v = def;
    if (_h) nvs_get_u8(_h, key, &v);
    return v;
}

size_t Preferences::putUChar(const char *key, uint8_t v)
{
    if (!_h || _ro || nvs_set_u8(_h, key, v) != ESP_OK) return 0;
    nvs_commit(_h);
    return 1;
}

uint32_t Preferences::getULong(const char *key, uint32_t def)
{
    uint32_t v = def;
    if (_h) nvs_get_u32(_h, key, &v);
    return v;
}

size_t Preferences::putULong(const char *key, uint32_t v)
{
    if (!_h || _ro || nvs_set_u32(_h, key, v) != ESP_OK) return 0;
    nvs_commit(_h);
    return sizeof(v);
}

float Preferences::getFloat(const char *key, float def)
{
    float v = def;
    size_t n = sizeof(v);
    if (_h) nvs_get_blob(_h, key, &v, &n);
    return v;
}

size_t Preferences::putFloat(const char *key, float v)
{
    if (!_h || _ro || nvs_set_blob(_h, key, &v, sizeof(v)) != ESP_OK) return 0;
    nvs_commit(_h);
    return sizeof(v);
}

bool Preferences::remove(const char *key)
{
    if (!_h || _ro || nvs_erase_key(_h, key) != ESP_OK) return false;
    nvs_commit(_h);
    return true;
}
