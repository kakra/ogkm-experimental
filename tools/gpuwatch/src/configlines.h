// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <utility>
#include <vector>

// A "key = value" file edited in place: comments, blank lines, unknown
// and hand-written entries keep their lines; a value set replaces its
// key's line or goes to the end. For gpuwatch-sensors.conf ("key =
// value") and gpuwatch-layer.conf ("blacklist=name", repeated).
class ConfigLines
{
public:
    explicit ConfigLines(const std::string &text = std::string());

    bool has(const std::string &key) const;
    // The value of the key's last line, empty if none.
    std::string value(const std::string &key) const;
    // Sets the key's value: its first line is replaced, further ones go;
    // a new key is appended. spaced writes "key = value", else "key=value".
    void set(const std::string &key, const std::string &value, bool spaced = true);
    void remove(const std::string &key);
    // Keys and values of all entries, in their order.
    std::vector<std::pair<std::string, std::string>> entries() const;
    // A key given many times, such as blacklist=: all its values, and
    // setting them anew in place of the first and dropping the others.
    std::vector<std::string> values(const std::string &key) const;
    void setValues(const std::string &key, const std::vector<std::string> &values, bool spaced = false);

    std::string text() const;

private:
    // The key of a line, empty for comments and blank lines.
    static bool parse(const std::string &line, std::string &key, std::string &value);
    std::vector<std::string> m_lines;
};
