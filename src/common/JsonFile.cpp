#include "common/JsonFile.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <sstream>

namespace livedaw::json
{
namespace
{
    bool isScalar (const Json& j) { return ! j.is_object() && ! j.is_array(); }

    /** Two-space indent; arrays of plain values on one line, so step lists read naturally. */
    void print (const Json& j, std::string& out, int indent)
    {
        const std::string pad (static_cast<std::size_t> (indent), ' ');
        const std::string inner (static_cast<std::size_t> (indent + 2), ' ');
        if (j.is_object())
        {
            if (j.empty()) { out += "{}"; return; }
            out += "{\n";
            bool first = true;
            for (const auto& [key, value] : j.items())
            {
                out += (first ? "" : ",\n") + inner + Json (key).dump() + ": ";
                print (value, out, indent + 2);
                first = false;
            }
            out += "\n" + pad + "}";
        }
        else if (j.is_array())
        {
            if (std::all_of (j.begin(), j.end(), isScalar))
            {
                out += "[";
                for (std::size_t i = 0; i < j.size(); ++i)
                    out += (i > 0 ? ", " : "") + j[i].dump();
                out += "]";
                return;
            }
            out += "[\n";
            for (std::size_t i = 0; i < j.size(); ++i)
            {
                out += (i > 0 ? ",\n" : "") + inner;
                if (j[i].is_object() && ! j[i].empty() && std::all_of (j[i].begin(), j[i].end(), isScalar))
                {
                    // Small flat objects (clips) on one line.
                    out += "{ ";
                    bool first = true;
                    for (const auto& [key, value] : j[i].items())
                    {
                        out += (first ? "" : ", ") + Json (key).dump() + ": " + value.dump();
                        first = false;
                    }
                    out += " }";
                }
                else
                {
                    print (j[i], out, indent + 2);
                }
            }
            out += "\n" + pad + "]";
        }
        else
        {
            out += j.dump();
        }
    }

}

Json number (double v)
{
    if (std::floor (v) == v && std::abs (v) < 1e15)
        return static_cast<std::int64_t> (v);
    return v;
}

Json number (float v)
{
    char buf[32];
    const auto result = std::to_chars (buf, buf + sizeof buf, v);
    return number (std::stod (std::string (buf, result.ptr)));
}

std::string print (const Json& j)
{
    std::string out;
    print (j, out, 0);
    return out + "\n";
}

std::optional<std::string> readTextFile (const std::filesystem::path& file)
{
    std::ifstream in (file, std::ios::binary);
    if (! in)
        return std::nullopt;
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string writeTextFileAtomically (const std::filesystem::path& file, const std::string& text)
{
    auto temp = file;
    temp += ".saving";
    {
        std::ofstream out (temp, std::ios::binary | std::ios::trunc);
        if (! out)
            return "couldn't write " + temp.string();
        out << text;
        out.flush();
        if (! out)
            return "couldn't write " + temp.string() + " (disk full?)";
    }
    std::error_code ec;
    std::filesystem::rename (temp, file, ec);
    if (ec)
    {
        std::filesystem::remove (temp, ec);
        return "couldn't save " + file.string() + ": " + ec.message();
    }
    return {};
}
}
