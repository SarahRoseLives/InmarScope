// Reassembles the packets of one EGC message into its text.
//
// Each EGC packet is sent as two descriptors with the same header layout:
// 0xB1 ("double header, part 1", the first 16 bytes of text) and 0xB2
// ("double header, part 2", the rest of the packet). The header carries the
// message ID, a packet sequence number starting at 1, and a continuation bit
// that is clear on the last part 2 of the message. SatDump's EGCMessageParser
// orders the parts the same way (packet * 2 + part) and joins them with
// nothing in between.
//
// Parts are held by (packet, part):
//   - consecutive parts join with nothing added, so a word or a position
//     split across two parts reads as it was sent;
//   - a part already held is a repeat and is ignored;
//   - a missing part shows as kGapMarker until a repeat broadcast fills it.
// Header-only and free of the store so it can be tested on its own
// (tools/egc_assembly_selftest.cpp).
#pragma once

#include <map>
#include <string>

class EgcAssembly
{
public:
    // Shown where one or more parts are missing.
    static constexpr const char* kGapMarker = " [...] ";

    // packetNo: 1..255 from the header. part: 1 for 0xB1, 2 for 0xB2.
    // continuation: the header's continuation bit.
    // Returns true when the text changed.
    bool add(int packetNo, int part, bool continuation, const std::string& text)
    {
        if (packetNo < 1 || packetNo > 255 || (part != 1 && part != 2))
            return false;
        const int key = packetNo * 2 + (part - 1);
        if (part == 2 && !continuation)
            finalKey_ = key;
        if (!parts_.emplace(key, text).second)
            return false; // repeat of a part already held
        return rebuild();
    }

    // True if this part is already held with different text. Parts are
    // CRC-checked, so a genuine repeat is identical: different text means a
    // different message using the same ID, which must not be dropped.
    bool conflicts(int packetNo, int part, const std::string& text) const
    {
        auto it = parts_.find(packetNo * 2 + (part - 1));
        return it != parts_.end() && it->second != text;
    }

    const std::string& text() const { return text_; }

    // True once the last part has arrived and nothing before it is missing.
    bool complete() const
    {
        if (finalKey_ < 0)
            return false;
        for (int k = kFirstKey; k <= finalKey_; ++k)
            if (!parts_.count(k))
                return false;
        return true;
    }

    bool empty() const { return parts_.empty(); }

private:
    static constexpr int kFirstKey = 2; // packet 1, part 1

    bool rebuild()
    {
        int last = parts_.empty() ? kFirstKey - 1 : parts_.rbegin()->first;
        if (finalKey_ > last)
            last = finalKey_;
        std::string s;
        bool inGap = false;
        for (int k = kFirstKey; k <= last; ++k)
        {
            auto it = parts_.find(k);
            if (it == parts_.end())
            {
                if (!inGap)
                    s += kGapMarker;
                inGap = true;
                continue;
            }
            s += it->second;
            inGap = false;
        }
        if (s == text_)
            return false;
        text_ = std::move(s);
        return true;
    }

    std::map<int, std::string> parts_;
    int finalKey_ = -1;
    std::string text_;
};
