// SPDX-License-Identifier: MIT
#include "settingsundo.h"

void SettingsUndo::start(const Values &now)
{
    m_active = true;
    m_base = now;
    m_now = now;
}

void SettingsUndo::clear()
{
    m_active = false;
    m_base.clear();
    m_now.clear();
}

void SettingsUndo::set(const std::string &key, const std::string &value)
{
    if (!m_active)
        return;
    // A field that came up while the page was open starts as not set.
    if (!m_base.count(key))
        m_base[key] = std::string();
    m_now[key] = value;
}

SettingsUndo::Values SettingsUndo::merge(const Values &outside)
{
    if (!m_active)
        return outside;
    Values result = outside;
    // Keys on either side: a field removed outside reads "".
    std::vector<std::string> keys;
    for (const auto &[key, value] : outside)
        keys.push_back(key);
    for (const auto &[key, value] : m_now) {
        if (!outside.count(key))
            keys.push_back(key);
    }
    for (const std::string &key : keys) {
        if (changed(key)) {
            result[key] = m_now[key];
        } else {
            const auto it = outside.find(key);
            const std::string v = it == outside.end() ? std::string() : it->second;
            m_base[key] = v;
            m_now[key] = v;
            result[key] = v;
        }
    }
    return result;
}

std::string SettingsUndo::value(const std::string &key) const
{
    const auto it = m_now.find(key);
    return it == m_now.end() ? std::string() : it->second;
}

std::string SettingsUndo::base(const std::string &key) const
{
    const auto it = m_base.find(key);
    return it == m_base.end() ? std::string() : it->second;
}

bool SettingsUndo::changed(const std::string &key) const
{
    return m_active && value(key) != base(key);
}

bool SettingsUndo::anyChanged() const
{
    return !changedKeys().empty();
}

std::vector<std::string> SettingsUndo::changedKeys() const
{
    std::vector<std::string> keys;
    for (const auto &[key, value] : m_now) {
        if (changed(key))
            keys.push_back(key);
    }
    return keys;
}

std::string SettingsUndo::revert(const std::string &key)
{
    const std::string v = base(key);
    if (m_active)
        m_now[key] = v;
    return v;
}

SettingsUndo::Values SettingsUndo::revertAll()
{
    Values back;
    for (const std::string &key : changedKeys())
        back[key] = revert(key);
    return back;
}
