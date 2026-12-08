#ifndef _XIAOZHI_SD_CARD_H_
#define _XIAOZHI_SD_CARD_H_

#include <string>
#include "sd_protocol_types.h"

// 移植自官方 main/boards/jiuchuan-s3/sd_card.h，仅本板型使用
#define CONFIG_ENABLE_INTERNAL_PULLUP false
#define CONFIG_DEFAULT_MOUNT_POINT "/sdcard"

class SdCard {
public:
    static constexpr const char* kMountPoint = CONFIG_DEFAULT_MOUNT_POINT;
    SdCard() = default;
    ~SdCard();
    SdCard(const SdCard&) = delete;
    SdCard& operator=(const SdCard&) = delete;
    bool Init();
    void DeInit();
    bool IsMounted() const { return mounted_; }
    sdmmc_card_t* GetCard() const { return card_; }
    std::string GetMountPoint() const { return kMountPoint; }
    bool ListDir(const std::string& path, std::string& out, size_t capacity, size_t& count, size_t index = 0) const;
    bool Exists(const std::string& path) const;
    FILE* Open(const std::string& path, const std::string& mode);
    bool Close(FILE* file);
    bool Read(FILE* file, void* buffer, const size_t capacity, size_t& read_size);
    bool Mkdir(const std::string& path);

private:
    static std::string FullPath(const std::string& path);
    static bool EnsureParentDir(const std::string& path);
    sdmmc_card_t* card_{nullptr};
    bool mounted_{false};
};

#endif // _XIAOZHI_SD_CARD_H_
