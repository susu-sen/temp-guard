#include <cstdio>
#include <cstring>
#include <cerrno>
#include <sys/stat.h>
#include <dirent.h>

#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "config.h"
#include "sd_card.h"

#define TAG "SdCard"

// 本板 microSD 板载 1-bit SDIO：CLK=39 / CMD=38 / D0=40
#define SD_CLK SD_CLK_PIN
#define SD_CMD SD_CMD_PIN
#define SD_D0  SD_D0_PIN

SdCard::~SdCard() {
    DeInit();
}

bool SdCard::Init() {
    if (mounted_) return true;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.flags = (host.flags & ~(SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_8BIT)) | SDMMC_HOST_FLAG_1BIT;
    host.max_freq_khz = SDMMC_FREQ_PROBING;  // 1-bit + 长飞线先用探测频率，稳了再提速

    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = 1;
    slot_config.clk = SD_CLK;
    slot_config.cmd = SD_CMD;
    slot_config.d0 = SD_D0;
    slot_config.d1 = GPIO_NUM_NC;
    slot_config.d2 = GPIO_NUM_NC;
    slot_config.d3 = GPIO_NUM_NC;
    slot_config.cd = SDMMC_SLOT_NO_CD;
    slot_config.wp = SDMMC_SLOT_NO_WP;
#if CONFIG_ENABLE_INTERNAL_PULLUP
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
#endif

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {};
    mount_config.format_if_mount_failed = false;
    mount_config.max_files = 8;
    mount_config.allocation_unit_size = 16 * 1024;

    sdmmc_card_t* card = nullptr;
    auto ret = esp_vfs_fat_sdmmc_mount(kMountPoint, &host, &slot_config, &mount_config, &card);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD mount failed: %s", esp_err_to_name(ret));
        card = nullptr;
        mounted_ = false;
        return false;
    }
    mounted_ = true;
    card_ = card;
    sdmmc_card_print_info(stdout, card_);
    ESP_LOGI(TAG, "SD mounted at %s", kMountPoint);
    return true;
}

void SdCard::DeInit() {
    if (!mounted_ || card_ == nullptr) return;
    auto ret = esp_vfs_fat_sdcard_unmount(kMountPoint, card_);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD unmount failed: %s", esp_err_to_name(ret));
    }
    card_ = nullptr;
    mounted_ = false;
}

std::string SdCard::FullPath(const std::string& path) {
    const std::string root = kMountPoint;
    const bool under_root = path == root ||
        (path.size() > root.size() && path.compare(0, root.size(), root) == 0 && path[root.size()] == '/');
    if (under_root) return path;
    std::string relative_path = path;
    while (!relative_path.empty() && relative_path.front() == '/') {
        relative_path.erase(relative_path.begin());
    }
    return std::string(kMountPoint) + "/" + relative_path;
}

bool SdCard::EnsureParentDir(const std::string& path) {
    size_t slash_pos = path.find_last_of('/');
    if (slash_pos == std::string::npos) return true;
    const std::string dir = path.substr(0, slash_pos);
    const size_t root_len = std::string(kMountPoint).size();
    if (dir.size() <= root_len) return true;
    for (size_t i = root_len + 1; i <= dir.size(); i++) {
        if (i != dir.size() && dir[i] != '/') continue;
        const std::string sub = dir.substr(0, i);
        if (mkdir(sub.c_str(), 0777) != 0 && errno != EEXIST) {
            ESP_LOGE(TAG, "mkdir %s failed, errno=%d", sub.c_str(), errno);
            return false;
        }
    }
    return true;
}

bool SdCard::ListDir(const std::string& path, std::string& out, size_t capacity, size_t& count, size_t index) const {
    out = "[]";
    count = 0;
    if (!mounted_) {
        ESP_LOGW(TAG, "SD not mounted");
        return false;
    }
    if (capacity < 512) return false;
    const std::string full_path = FullPath(path);
    DIR* dir = opendir(full_path.c_str());
    if (dir == nullptr) {
        ESP_LOGW(TAG, "opendir %s failed, errno=%d", full_path.c_str(), errno);
        return false;
    }
    size_t seen = 0;
    bool more = false;
    out = "[";
    while (auto* entry = readdir(dir)) {
        if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0) continue;
        if (seen < index) { ++seen; continue; }
        bool is_dir = false;
        if (entry->d_type == DT_DIR) {
            is_dir = true;
        } else if (entry->d_type == DT_REG) {
            is_dir = false;
        } else {
            const std::string child = full_path + "/" + entry->d_name;
            struct stat st = {};
            is_dir = (stat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
        }
        std::string item;
        if (count > 0) item += ',';
        item += '"';
        for (const char* p = entry->d_name; *p; ++p) {
            const unsigned char ch = static_cast<unsigned char>(*p);
            switch (ch) {
                case '"': item += "\\\""; break;
                case '\\': item += "\\\\"; break;
                case '\n': item += "\\n"; break;
                case '\r': item += "\\r"; break;
                case '\t': item += "\\t"; break;
                default:
                    if (ch < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
                        item += buf;
                    } else {
                        item += static_cast<char>(ch);
                    }
            }
        }
        if (is_dir) item += '/';
        item += '"';
        if (out.size() + item.size() + 1 > capacity) { more = true; break; }
        out += item;
        ++count;
        ++seen;
    }
    out += ']';
    closedir(dir);
    return more;
}

bool SdCard::Exists(const std::string& path) const {
    if (!mounted_) return false;
    struct stat st = {};
    return stat(FullPath(path).c_str(), &st) == 0;
}

FILE* SdCard::Open(const std::string& path, const std::string& mode) {
    if (!mounted_ || mode.empty()) return nullptr;
    const std::string full_path = FullPath(path);
    FILE* fp = fopen(full_path.c_str(), mode.c_str());
    if (fp == nullptr && errno == ENOENT && mode.find_first_of("wa") != std::string::npos) {
        if (!EnsureParentDir(full_path)) return nullptr;
        fp = fopen(full_path.c_str(), mode.c_str());
    }
    if (fp == nullptr) {
        ESP_LOGW(TAG, "open %s (mode=%s) failed, errno=%d", full_path.c_str(), mode.c_str(), errno);
    }
    return fp;
}

bool SdCard::Close(FILE* file) {
    return (file == nullptr) ? false : (fclose(file) == 0);
}

bool SdCard::Read(FILE* file, void* buffer, const size_t capacity, size_t& read_size) {
    read_size = 0;
    if (file == nullptr || buffer == nullptr || capacity == 0) return false;
    read_size = fread(buffer, 1, capacity, file);
    if (ferror(file)) {
        ESP_LOGE(TAG, "read failed, errno=%d", errno);
        read_size = 0;
        return false;
    }
    return true;
}

bool SdCard::Mkdir(const std::string& path) {
    if (!mounted_) return false;
    std::string dir = FullPath(path);
    constexpr size_t mount_len = std::strlen(kMountPoint);
    while (dir.size() > mount_len && dir.back() == '/') dir.pop_back();
    if (dir.size() <= mount_len) return true;
    for (size_t pos = mount_len + 1; pos <= dir.size(); ++pos) {
        if (pos < dir.size() && dir[pos] != '/') continue;
        const std::string sub = dir.substr(0, pos);
        if (mkdir(sub.c_str(), 0777) != 0 && errno != EEXIST) return false;
    }
    return true;
}
