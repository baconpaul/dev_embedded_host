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

#ifndef DEH_APP_PARAM_TREE_H
#define DEH_APP_PARAM_TREE_H

#include <map>
#include <string>
#include <vector>

namespace deh
{

struct ParamRow
{
    int depth{0};
    bool group{false};
    std::string label;
    // a group's identity across rebuilds
    std::string key;
    // params under a group
    int count{0};
    bool expanded{false};
    // index into the params built from, -1 for a group
    int param{-1};
};

// the visible rows of params folded by module path, in the plugin's own order
class ParamTree
{
  public:
    // names and module paths ("Osc/1"), one each per param
    void build(const std::vector<std::string> &names, const std::vector<std::string> &modules);
    const std::vector<ParamRow> &rows() const { return rows_; }
    int groupCount() const { return (int)nodes_.size() - 1; }

    void toggle(const std::string &key);
    void setAllOpen(bool open);
    // opens the groups holding it; its row, or -1
    int reveal(int param);
    int rowOf(int param) const;

  private:
    struct Item
    {
        bool group;
        int index;
    };
    struct Node
    {
        std::string name;
        std::string key;
        int depth{0};
        int parent{-1};
        // groups and params in the order they first appear
        std::vector<Item> items;
        std::map<std::string, int> children;
        int total{0};
    };

    int child(int parent, const std::string &name);
    bool isOpen(const Node &n) const;
    void flatten();
    void flattenNode(int node);

    std::vector<std::string> names_;
    std::vector<Node> nodes_;
    // the node each param sits in
    std::vector<int> nodeOf_;
    std::vector<ParamRow> rows_;
    // groups opened or closed by hand; the rest start closed
    std::map<std::string, bool> open_;
};

} // namespace deh

#endif // DEH_APP_PARAM_TREE_H
