// ============================================================
//  CalendarApp.h —— 日历行程 App 核心(界面 + 状态 + 存储)
// ============================================================
// 纯 C++ 实现，依赖 Otter 框架的图层/绘制接口。
// 功能：
//   - 月历网格，高亮今天，点选某天
//   - 行程数据按日期存储，持久化到 app 私有目录(纯文本)
//   - 上/下月切换
// 文字渲染由 ES 字形后端(中文字体)提供。
// ============================================================

#pragma once

#include "OtterWindowFactory.h"

#include <ctime>
#include <map>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>

namespace OtterCal
{
    // 日期键：year*10000 + month*100 + day
    inline int date_key(int y, int m, int d) { return y * 10000 + m * 100 + d; }

    // 某年某月的天数
    inline int days_in_month(int year, int month)
    {
        static const int t[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
        if (month == 2)
        {
            bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
            return leap ? 29 : 28;
        }
        return t[(month - 1) % 12];
    }

    // 某年某月 1 号是星期几(0=周日 .. 6=周六)，Zeller 公式
    inline int first_weekday(int year, int month)
    {
        int y = year, m = month, d = 1;
        if (m < 3) { m += 12; y -= 1; }
        int k = y % 100, j = y / 100;
        int h = (d + 13 * (m + 1) / 5 + k + k / 4 + j / 4 + 5 * j) % 7;
        // Zeller: 0=周六..6=周五 → 转为 0=周日
        return (h + 6) % 7;
    }

    // 行程存储：日期键 → 多条行程文本
    class ScheduleStore
    {
    public:
        void set_path(const std::string& path) { path_ = path; }

        void load()
        {
            data_.clear();
            if (path_.empty()) return;
            std::ifstream f(path_);
            if (!f) return;
            // 格式：每行 "dateKey\ttext"
            std::string line;
            while (std::getline(f, line))
            {
                if (line.empty()) continue;
                size_t tab = line.find('\t');
                if (tab == std::string::npos) continue;
                int key = std::atoi(line.substr(0, tab).c_str());
                data_[key].push_back(line.substr(tab + 1));
            }
        }

        void save() const
        {
            if (path_.empty()) return;
            std::ofstream f(path_, std::ios::trunc);
            if (!f) return;
            for (const auto& [key, items] : data_)
                for (const std::string& s : items)
                    f << key << '\t' << s << '\n';
        }

        const std::vector<std::string>* get(int key) const
        {
            auto it = data_.find(key);
            return it != data_.end() ? &it->second : nullptr;
        }

        bool has(int key) const { return data_.count(key) > 0; }
        int count(int key) const { auto p = get(key); return p ? (int)p->size() : 0; }

        void add(int key, const std::string& text)
        {
            data_[key].push_back(text);
            save();
        }

        void clear_day(int key)
        {
            data_.erase(key);
            save();
        }

    private:
        std::string path_;
        std::map<int, std::vector<std::string>> data_;
    };
}
