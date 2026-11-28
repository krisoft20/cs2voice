#pragma once

namespace regions {
    void init(const std::wstring& data_dir);
    void cleanup();
    void refresh();
    void block(const std::vector<std::string>& ids);
}
