#include "ChannelMetadata.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

namespace subguard
{

namespace
{
    constexpr std::uint64_t maxChunkRead = 64ull << 20;     // metadata chunks read up to 64 MB (an Atmos axml can be large)

    std::uint32_t le32 (const unsigned char* p) { return (std::uint32_t) p[0] | ((std::uint32_t) p[1] << 8) | ((std::uint32_t) p[2] << 16) | ((std::uint32_t) p[3] << 24); }
    std::uint16_t le16 (const unsigned char* p) { return (std::uint16_t) (p[0] | (p[1] << 8)); }
    std::uint64_t le64 (const unsigned char* p) { return (std::uint64_t) le32 (p) | ((std::uint64_t) le32 (p + 4) << 32); }

    std::string upper (std::string s)
    {
        for (auto& c : s)
            c = (char) std::toupper ((unsigned char) c);
        return s;
    }

    std::string trim (const std::string& s)
    {
        const auto a = s.find_first_not_of (" \t\r\n");
        if (a == std::string::npos)
            return {};
        return s.substr (a, s.find_last_not_of (" \t\r\n") - a + 1);
    }

    // The text between <tag> and </tag> in `block`, from `from`
    std::string tagValue (const std::string& block, const std::string& tag, size_t from = 0)
    {
        const auto a = block.find ("<" + tag + ">", from);
        if (a == std::string::npos)
            return {};
        const auto start = a + tag.size() + 2;
        const auto b = block.find ("</" + tag + ">", start);
        return b == std::string::npos ? std::string() : trim (block.substr (start, b - start));
    }

    // An attribute's value in the start tag that begins at `at`
    std::string attribute (const std::string& xml, size_t at, const std::string& name)
    {
        const auto end = xml.find ('>', at);
        const auto a = xml.find (name + "=\"", at);
        if (a == std::string::npos || a > end)
            return {};
        const auto start = a + name.size() + 2;
        const auto b = xml.find ('"', start);
        return b == std::string::npos ? std::string() : xml.substr (start, b - start);
    }

    ChannelDeclaration fromMask (std::uint32_t mask, int numChannels)
    {
        static const char* names[] = { "FL", "FR", "FC", "LFE", "BL", "BR", "FLC", "FRC", "BC", "SL", "SR", "TC", "TFL", "TFC", "TFR", "TBL", "TBC", "TBR" };
        ChannelDeclaration d;
        d.source = ChannelDeclaration::Source::channelMask;
        d.names.assign ((size_t) numChannels, {});
        d.roles.assign ((size_t) numChannels, -1);
        int ch = 0;

        for (int bit = 0; bit < 32 && ch < numChannels; ++bit)
            if (mask & (1u << bit))
            {
                d.names[(size_t) ch] = bit < 18 ? names[bit] : "bit " + std::to_string (bit);
                d.roles[(size_t) ch] = bit == 0 ? 0 : bit == 1 ? 2 : bit == 2 ? 1 : bit == 3 ? 3 : 4;
                ++ch;
            }

        return d;
    }

    ChannelDeclaration fromIxml (const std::string& xml, int numChannels)
    {
        ChannelDeclaration d;
        d.source = ChannelDeclaration::Source::ixml;
        d.names.assign ((size_t) numChannels, {});
        d.roles.assign ((size_t) numChannels, -1);
        const auto list = xml.find ("<TRACK_LIST>");

        for (auto at = list == std::string::npos ? std::string::npos : xml.find ("<TRACK>", list); at != std::string::npos; at = xml.find ("<TRACK>", at + 7))
        {
            const auto end = xml.find ("</TRACK>", at);
            if (end == std::string::npos)
                break;

            const auto block = xml.substr (at, end - at);
            auto index = tagValue (block, "INTERLEAVE_INDEX");      // the channel's place in the file
            if (index.empty())
                index = tagValue (block, "CHANNEL_INDEX");
            const auto name = tagValue (block, "NAME");
            const int ch = std::atoi (index.c_str()) - 1;

            if (ch >= 0 && ch < numChannels && ! name.empty() && d.names[(size_t) ch].empty())
            {
                d.names[(size_t) ch] = name;
                d.roles[(size_t) ch] = ChannelMetadata::roleOf (name);
            }
        }

        return d;
    }

    ChannelDeclaration fromAdm (const std::string& chna, const std::string& axml, int numChannels)
    {
        ChannelDeclaration d;
        d.source = ChannelDeclaration::Source::adm;
        d.names.assign ((size_t) numChannels, {});
        d.roles.assign ((size_t) numChannels, -1);

        if (chna.size() < 4)
            return d;

        const auto* p = (const unsigned char*) chna.data();
        const int numIds = le16 (p + 2);

        for (int k = 0; k < numIds && 4 + (size_t) (k + 1) * 40 <= chna.size(); ++k)
        {
            const auto* e = p + 4 + (size_t) k * 40;
            const int ch = (int) le16 (e) - 1;                      // track index, from 1
            const std::string ref ((const char*) e + 14, 14);       // AT_yyyyxxxx_nn (or AC_...)

            if (ch < 0 || ch >= numChannels || ! d.names[(size_t) ch].empty() || ref.size() < 11 || (ref.compare (0, 3, "AT_") != 0 && ref.compare (0, 3, "AC_") != 0))
                continue;

            const auto digits = upper (ref.substr (3, 8));
            const auto type = digits.substr (0, 4);
            std::string label, name;
            const auto at = axml.find ("audioChannelFormatID=\"AC_" + digits + "\"");

            if (at != std::string::npos)
            {
                const auto start = axml.rfind ('<', at);
                const auto end = axml.find ("</audioChannelFormat>", at);
                const auto block = axml.substr (start, end == std::string::npos ? std::string::npos : end - start);
                name = attribute (block, 0, "audioChannelFormatName");
                label = tagValue (block, "speakerLabel");
            }
            else if (type == "0001")
            {
                // ITU-R BS.2094 common definitions (IDs under 1000 hex)
                const long id = std::strtol (digits.substr (4).c_str(), nullptr, 16);
                const char* common[] = { "", "M+030", "M-030", "M+000", "LFE" };
                label = id >= 1 && id <= 4 ? common[id] : id < 0x1000 ? "common speaker " + digits : "";
            }

            d.names[(size_t) ch] = ! label.empty() ? label : name;

            if (type != "0001")
                d.roles[(size_t) ch] = 4;                           // objects, matrix, HOA, binaural: not a bed speaker
            else if (! label.empty() && label.compare (0, 15, "common speaker ") == 0)
                d.roles[(size_t) ch] = 4;
            else
            {
                const int fromLabel = label.empty() ? -1 : ChannelMetadata::roleOf (label);
                d.roles[(size_t) ch] = fromLabel >= 0 ? fromLabel : name.empty() ? -1 : ChannelMetadata::roleOf (name);
            }
        }

        return d;
    }
}

std::array<int, 4> ChannelDeclaration::screenAndLfe() const
{
    std::array<int, 4> found { { -1, -1, -1, -1 } };
    std::array<int, 4> count {};

    for (size_t ch = 0; ch < roles.size(); ++ch)
        if (roles[ch] >= 0 && roles[ch] < 4)
        {
            found[(size_t) roles[ch]] = (int) ch;
            ++count[(size_t) roles[ch]];
        }

    for (int c = 0; c < 4; ++c)
        if (count[(size_t) c] != 1)
            found[(size_t) c] = -1;

    return found;
}

bool ChannelDeclaration::complete() const
{
    const auto f = screenAndLfe();
    return std::all_of (f.begin(), f.end(), [] (int i) { return i >= 0; });
}

int ChannelMetadata::roleOf (const std::string& raw)
{
    auto name = upper (trim (raw));

    if (const auto colon = name.rfind (':'); colon != std::string::npos)
        name = name.substr (colon + 1);                             // urn:itu:bs:2051:0:speaker:M+030

    if (name.compare (0, 3, "RC_") == 0)
        name = name.substr (3);                                     // Dolby room-centric labels

    // BS.2051 labels: M+030 left, M-030 right, M+000 centre, LFE1 the LFE; any other a speaker
    if (name.size() >= 3 && (name[0] == 'M' || name[0] == 'U' || name[0] == 'B' || name[0] == 'T') && (name[1] == '+' || name[1] == '-')
        && std::all_of (name.begin() + 2, name.end(), [] (char c) { return std::isdigit ((unsigned char) c) || c == 'S' || c == 'C'; }))
    {
        const int angle = std::atoi (name.c_str() + 2);
        if (name[0] == 'M' && angle == 30)
            return name[1] == '+' ? 0 : 2;
        if (name[0] == 'M' && angle == 0)
            return 1;
        return 4;
    }

    std::string compact;
    for (char c : name)
        if (c != ' ' && c != '_' && c != '-' && c != '.')
            compact += c;

    struct Entry { const char* name; int role; };
    static const Entry table[] = {
        { "L", 0 }, { "LEFT", 0 }, { "FL", 0 }, { "FRONTLEFT", 0 }, { "LEFTFRONT", 0 }, { "ROOMCENTRICLEFT", 0 },
        { "R", 2 }, { "RIGHT", 2 }, { "FR", 2 }, { "FRONTRIGHT", 2 }, { "RIGHTFRONT", 2 }, { "ROOMCENTRICRIGHT", 2 },
        { "C", 1 }, { "CENTER", 1 }, { "CENTRE", 1 }, { "CTR", 1 }, { "FC", 1 }, { "FRONTCENTER", 1 }, { "FRONTCENTRE", 1 },
        { "ROOMCENTRICCENTER", 1 }, { "ROOMCENTRICCENTRE", 1 },
        { "LFE", 3 }, { "LFE1", 3 }, { "SW", 3 }, { "SUB", 3 }, { "SUBWOOFER", 3 }, { "LOWFREQUENCYEFFECTS", 3 }, { "LOWFREQUENCYEFFECTS1", 3 },
        { "LOWFREQUENCYEFFECT", 3 }, { "ROOMCENTRICLFE", 3 },
    };
    static const char* others[] = { "LS", "RS", "LSS", "RSS", "LSR", "RSR", "LRS", "RRS", "LB", "RB", "LW", "RW", "CS", "BS", "LC", "RC",
                                    "LTF", "RTF", "LTM", "RTM", "LTR", "RTR", "LTB", "RTB", "LTS", "RTS", "TS", "VOG", "SL", "SR",
                                    "BL", "BR", "BC", "TC", "TFL", "TFR", "TFC", "TBL", "TBR", "TBC", "FLC", "FRC", "LFE2", "LFE3" };
    const auto lookUp = [&] (const std::string& s)
    {
        for (const auto& e : table)
            if (s == e.name)
                return e.role;
        for (const char* o : others)
            if (s == o)
                return 4;
        return -1;
    };

    if (const int r = lookUp (compact); r >= 0)
        return r;

    for (const char* word : { "SURROUND", "REAR", "TOP", "HEIGHT", "SIDE", "BACK", "WIDE", "OVERHEAD", "ROOMCENTRIC" })
        if (compact.find (word) != std::string::npos)
            return 4;

    // A track name ending with its channel: "Mix_L", "Stem C", "Print.LFE"
    const auto cut = name.find_last_of (" _-.");
    return cut == std::string::npos ? -1 : lookUp (name.substr (cut + 1));
}

std::vector<ChannelDeclaration> ChannelMetadata::read (std::istream& in, int numChannels)
{
    std::vector<ChannelDeclaration> found;
    unsigned char head[12];

    if (numChannels <= 0 || ! in.read ((char*) head, 12))
        return found;

    const std::string form ((const char*) head, 4), wave ((const char*) head + 8, 4);
    if ((form != "RIFF" && form != "RF64" && form != "BW64") || wave != "WAVE")
        return found;

    std::uint64_t dataSize64 = 0;
    std::uint32_t mask = 0;
    std::string ixml, axml, chna;

    for (;;)
    {
        unsigned char ck[8];
        if (! in.read ((char*) ck, 8))
            break;

        const std::string id ((const char*) ck, 4);
        std::uint64_t size = le32 (ck + 4);

        if (id == "data" && size == 0xFFFFFFFFu && dataSize64 > 0)
            size = dataSize64;

        const bool wanted = id == "ds64" || id == "fmt " || id == "iXML" || id == "axml" || id == "chna";

        if (wanted && size <= maxChunkRead)
        {
            std::string body ((size_t) size, '\0');
            if (! in.read (&body[0], (std::streamsize) size))
                break;

            const auto* b = (const unsigned char*) body.data();

            if (id == "ds64" && size >= 16)
                dataSize64 = le64 (b + 8);
            else if (id == "fmt " && size >= 24 && le16 (b) == 0xFFFE)
                mask = le32 (b + 20);
            else if (id == "iXML")
                ixml = body;
            else if (id == "axml")
                axml = body;
            else if (id == "chna")
                chna = body;

            if (size & 1)
                in.seekg (1, std::ios::cur);
        }
        else
        {
            in.seekg ((std::streamoff) (size + (size & 1)), std::ios::cur);
        }

        if (! in)
            break;
    }

    in.clear();

    if (! chna.empty())
        found.push_back (fromAdm (chna, axml, numChannels));
    if (ixml.find ("<TRACK_LIST>") != std::string::npos)
        found.push_back (fromIxml (ixml, numChannels));
    if (mask != 0)
        found.push_back (fromMask (mask, numChannels));

    // A declaration that names nothing is not one
    found.erase (std::remove_if (found.begin(), found.end(), [] (const ChannelDeclaration& d)
                 { return std::all_of (d.names.begin(), d.names.end(), [] (const std::string& n) { return n.empty(); }); }), found.end());
    return found;
}

std::vector<ChannelDeclaration> ChannelMetadata::read (const std::string& path, int numChannels)
{
    std::ifstream in (path, std::ios::binary);
    return in ? read (in, numChannels) : std::vector<ChannelDeclaration> {};
}

const char* ChannelMetadata::sourceName (ChannelDeclaration::Source s, bool french)
{
    switch (s)
    {
        case ChannelDeclaration::Source::adm:           return french ? "métadonnées ADM (chna / axml, UIT-R BS.2076)" : "ADM metadata (chna / axml, ITU-R BS.2076)";
        case ChannelDeclaration::Source::ixml:          return french ? "noms de pistes iXML" : "iXML track names";
        case ChannelDeclaration::Source::channelMask:   return french ? "masque de canaux WAV" : "WAV channel mask";
    }
    return "";
}

ChannelDecision ChannelMetadata::decide (const std::vector<ChannelDeclaration>& found, int numChannels, bool french)
{
    ChannelDecision d;
    d.names.assign ((size_t) std::max (numChannels, 0), {});
    const ChannelDeclaration* chosen = nullptr;

    for (const auto& f : found)
        if (f.complete())
        {
            if (chosen == nullptr)
                chosen = &f;
            else if (f.screenAndLfe() != chosen->screenAndLfe() && d.conflict.empty())
            {
                const auto describe = [] (const ChannelDeclaration& x)
                {
                    const auto m = x.screenAndLfe();
                    return "L " + std::to_string (m[0] + 1) + ", C " + std::to_string (m[1] + 1) + ", R " + std::to_string (m[2] + 1)
                           + ", LFE " + std::to_string (m[3] + 1);
                };
                d.conflict = std::string (sourceName (chosen->source, french)) + (french ? " : " : ": ") + describe (*chosen) + (french ? " ; " : "; ")
                             + sourceName (f.source, french) + (french ? " : " : ": ") + describe (f);
            }
        }

    if (chosen == nullptr)
        return d;

    d.channel = chosen->screenAndLfe();
    d.source = sourceName (chosen->source, french);
    d.settled = d.conflict.empty();

    for (size_t ch = 0; ch < d.names.size() && ch < chosen->names.size(); ++ch)
        d.names[ch] = chosen->names[ch];

    return d;
}

} // namespace subguard
