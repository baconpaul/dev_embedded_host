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

#include "param_tree.h"

namespace deh
{

namespace
{
std::vector<std::string> modulePath(const std::string &module)
{
    std::vector<std::string> parts;
    size_t at = 0;
    while (at <= module.size()) {
        auto slash = module.find('/', at);
        if (slash == std::string::npos)
            slash = module.size();
        if (slash > at)
            parts.push_back(module.substr(at, slash - at));
        at = slash + 1;
    }
    return parts;
}
} // namespace

int ParamTree::child(int parent, const std::string &name)
{
    auto &p = nodes_[(size_t)parent];
    if (auto it = p.children.find(name); it != p.children.end())
        return it->second;
    Node n;
    n.name = name;
    n.key = p.key + "/" + name;
    n.depth = p.depth + 1;
    n.parent = parent;
    int id = (int)nodes_.size();
    nodes_.push_back(std::move(n));
    nodes_[(size_t)parent].children.emplace(name, id);
    nodes_[(size_t)parent].items.push_back({true, id});
    return id;
}

void ParamTree::build(const std::vector<std::string> &names,
                      const std::vector<std::string> &modules)
{
    names_ = names;
    nodes_.clear();
    nodeOf_.assign(names.size(), 0);
    Node root;
    root.depth = -1;
    nodes_.push_back(std::move(root));
    for (size_t i = 0; i < names.size(); ++i) {
        int node = 0;
        if (i < modules.size())
            for (auto &part : modulePath(modules[i])) {
                node = child(node, part);
                ++nodes_[(size_t)node].total;
            }
        nodes_[(size_t)node].items.push_back({false, (int)i});
        nodeOf_[i] = node;
    }
    flatten();
}

bool ParamTree::isOpen(const Node &n) const
{
    auto it = open_.find(n.key);
    return it != open_.end() && it->second;
}

void ParamTree::flatten()
{
    rows_.clear();
    if (!nodes_.empty())
        flattenNode(0);
}

void ParamTree::flattenNode(int id)
{
    const auto &n = nodes_[(size_t)id];
    if (id != 0) {
        ParamRow r;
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
    for (auto &item : n.items) {
        if (item.group) {
            flattenNode(item.index);
            continue;
        }
        ParamRow r;
        r.depth = n.depth + 1;
        r.label = names_[(size_t)item.index];
        r.param = item.index;
        rows_.push_back(std::move(r));
    }
}

void ParamTree::toggle(const std::string &key)
{
    for (auto &n : nodes_)
        if (!n.key.empty() && n.key == key) {
            open_[key] = !isOpen(n);
            flatten();
            return;
        }
}

void ParamTree::setAllOpen(bool open)
{
    for (size_t i = 1; i < nodes_.size(); ++i)
        open_[nodes_[i].key] = open;
    flatten();
}

int ParamTree::reveal(int param)
{
    if (param < 0 || param >= (int)nodeOf_.size())
        return -1;
    if (int row = rowOf(param); row >= 0)
        return row;
    for (int n = nodeOf_[(size_t)param]; n > 0; n = nodes_[(size_t)n].parent)
        open_[nodes_[(size_t)n].key] = true;
    flatten();
    return rowOf(param);
}

int ParamTree::rowOf(int param) const
{
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].param == param)
            return (int)i;
    return -1;
}

} // namespace deh
