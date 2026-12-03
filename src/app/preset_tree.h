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

#ifndef DEH_APP_PRESET_TREE_H
#define DEH_APP_PRESET_TREE_H

#include "core/presets.h"

#include <map>
#include <string>
#include <vector>

namespace deh
{

enum class PresetGrouping
{
    Path,
    Category
};

struct PresetRow
{
    int depth{0};
    bool group{false};
    std::string label;
    // a group's identity across rebuilds
    std::string key;
    // presets under a group
    int count{0};
    bool expanded{false};
    // index into the index's presets, -1 for a group
    int preset{-1};
};

// the visible rows of the preset tree; groups first, then presets, each sorted ignoring case
class PresetTree
{
  public:
    void build(const presets::Index &index, PresetGrouping grouping);
    PresetGrouping grouping() const { return grouping_; }
    const std::vector<PresetRow> &rows() const { return rows_; }
    // total presets placed; a preset in two categories counts twice
    int placed() const { return placed_; }

    void toggle(const std::string &key);
    // opens the groups holding it; its row, or -1
    int reveal(int preset);
    int rowOf(int preset) const;

  private:
    struct Node
    {
        std::string name;
        std::string key;
        int depth{0};
        // sort key to node
        std::map<std::string, int> children;
        std::vector<int> presets;
        int total{0};
    };

    int child(int parent, const std::string &name);
    std::vector<std::vector<std::string>> groupPaths(const presets::Preset &p) const;
    bool isOpen(const Node &n) const;
    void flatten();
    void flattenNode(int node);

    const presets::Index *index_{nullptr};
    PresetGrouping grouping_{PresetGrouping::Path};
    std::vector<Node> nodes_;
    std::vector<PresetRow> rows_;
    // groups opened or closed by hand; the rest follow their depth
    std::map<std::string, bool> open_;
    int placed_{0};
};

} // namespace deh

#endif // DEH_APP_PRESET_TREE_H
