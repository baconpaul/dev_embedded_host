/*
 * dev_embedded_host
 *
 * A CLAP test host for macOS and Linux, with an emulated handheld for the
 * clap.embedded-hardware extension.
 *
 * Copyright 2026, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license.
 *
 * The source code and license are at https://github.com/baconpaul/dev_embedded_host
 */

#include "preset_tree.h"

#include <algorithm>
#include <cctype>

namespace deh
{

namespace
{
constexpr const char *kUncategorised = "Uncategorised";

std::string sortKey(const std::string &s)
{
    std::string k;
    for (char ch : s)
        k += (char)std::tolower((unsigned char)ch);
    // distinct names that differ only in case stay distinct
    return k + '\0' + s;
}
} // namespace

int PresetTree::child(int parent, const std::string &name)
{
    auto k = sortKey(name);
    auto it = nodes_[(size_t)parent].children.find(k);
    if (it != nodes_[(size_t)parent].children.end())
        return it->second;
    Node n;
    n.name = name;
    n.key = nodes_[(size_t)parent].key + "/" + name;
    n.depth = nodes_[(size_t)parent].depth + 1;
    int id = (int)nodes_.size();
    nodes_.push_back(std::move(n));
    nodes_[(size_t)parent].children.emplace(k, id);
    return id;
}

std::vector<std::vector<std::string>> PresetTree::groupPaths(const presets::Preset &p) const
{
    std::vector<std::vector<std::string>> out;
    if (grouping_ == PresetGrouping::Path) {
        std::vector<std::string> path{p.locationName.empty() ? "Presets" : p.locationName};
        for (auto &f : presets::folders(p))
            path.push_back(f);
        out.push_back(std::move(path));
        return out;
    }
    for (auto &c : presets::categories(p))
        out.push_back({c});
    if (out.empty())
        out.push_back({kUncategorised});
    return out;
}

void PresetTree::build(const presets::Index &index, PresetGrouping grouping)
{
    index_ = &index;
    grouping_ = grouping;
    nodes_.clear();
    Node root;
    root.key = grouping == PresetGrouping::Path ? "path:" : "category:";
    root.depth = -1;
    nodes_.push_back(std::move(root));
    placed_ = 0;
    for (size_t i = 0; i < index.presets.size(); ++i) {
        for (auto &path : groupPaths(index.presets[i])) {
            int node = 0;
            for (auto &part : path) {
                node = child(node, part);
                ++nodes_[(size_t)node].total;
            }
            nodes_[(size_t)node].presets.push_back((int)i);
            ++placed_;
        }
    }
    auto byName = [&](int a, int b) {
        auto ka = sortKey(presets::displayName(index.presets[(size_t)a]));
        auto kb = sortKey(presets::displayName(index.presets[(size_t)b]));
        return ka != kb ? ka < kb : a < b;
    };
    for (auto &n : nodes_)
        std::sort(n.presets.begin(), n.presets.end(), byName);
    flatten();
}

bool PresetTree::isOpen(const Node &n) const
{
    auto it = open_.find(n.key);
    return it != open_.end() ? it->second : n.depth == 0;
}

void PresetTree::flatten()
{
    rows_.clear();
    if (!nodes_.empty())
        flattenNode(0);
}

void PresetTree::flattenNode(int id)
{
    const auto &n = nodes_[(size_t)id];
    if (id != 0) {
        PresetRow r;
        r.depth = n.depth;
        r.group = true;
        r.label = n.name;
        r.key = n.key;
        r.count = n.total;
        r.expanded = isOpen(n);
        rows_.push_back(std::move(r));
        if (!rows_.back().expanded)
            return;
    }
    for (auto &[k, c] : n.children)
        flattenNode(c);
    for (int p : n.presets) {
        PresetRow r;
        r.depth = n.depth + 1;
        r.label = presets::displayName(index_->presets[(size_t)p]);
        r.preset = p;
        rows_.push_back(std::move(r));
    }
}

void PresetTree::toggle(const std::string &key)
{
    for (auto &n : nodes_)
        if (n.key == key) {
            open_[key] = !isOpen(n);
            flatten();
            return;
        }
}

int PresetTree::reveal(int preset)
{
    if (!index_ || preset < 0 || preset >= (int)index_->presets.size())
        return -1;
    if (int row = rowOf(preset); row >= 0)
        return row;
    auto paths = groupPaths(index_->presets[(size_t)preset]);
    std::string key = nodes_.empty() ? "" : nodes_[0].key;
    for (auto &part : paths.front()) {
        key += "/" + part;
        open_[key] = true;
    }
    flatten();
    return rowOf(preset);
}

int PresetTree::rowOf(int preset) const
{
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].preset == preset)
            return (int)i;
    return -1;
}

} // namespace deh
