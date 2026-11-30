// SPDX-License-Identifier: MIT
#pragma once

#include <map>
#include <string>
#include <vector>

// What the Settings page can take back: the values of its fields when the
// page was entered. Changes apply at once; the page offers to revert each
// changed field, or all, to that value, until it is left. Fields are named
// by keys, their values are strings ("" for a value that is not set).
class SettingsUndo
{
public:
    using Values = std::map<std::string, std::string>;

    // Entering the page: the values now are the ones to revert to.
    void start(const Values &now);
    // Leaving the page: nothing to take back any more.
    void clear();
    bool active() const { return m_active; }

    // The user set a field.
    void set(const std::string &key, const std::string &value);
    // The files changed outside gpuwatch: fields the user did not touch
    // take the new value as theirs and to revert to, those the user
    // changed keep the user's value. Returns the values the fields have
    // now, for the page and the files.
    Values merge(const Values &outside);

    std::string value(const std::string &key) const;
    // The value to revert to; "" for a field that was not there.
    std::string base(const std::string &key) const;
    // Changed since the page was entered (and not back at that value).
    bool changed(const std::string &key) const;
    bool anyChanged() const;
    std::vector<std::string> changedKeys() const;
    // Back to the value of the start: returns it.
    std::string revert(const std::string &key);
    // All changed fields back: their keys and values.
    Values revertAll();

private:
    bool m_active = false;
    Values m_base, m_now;
};
