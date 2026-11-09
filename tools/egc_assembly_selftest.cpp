// EGC packet assembly self-test: EgcAssembly on its own, then EgcLog.
// Build (MSYS2 MINGW64):
//   g++ -O2 -std=gnu++17 -Isrc tools/egc_assembly_selftest.cpp -o build/egc_assembly_selftest.exe
#include "decode/egc/egc_assembly.h"
#include "decode/message_log.h"

#include <iostream>
#include <string>

// EgcLog::add stores a new message through MessageStore when one is set.
// These tests set none, so the store is not linked; this keeps the linker happy.
void MessageStore::storeEgc(double, int, double, const std::string&, const std::string&,
                            const std::string&, int, const std::string&, int) {}

#define REQUIRE(x) do { if(!(x)) { std::cerr << "FAILED line " << __LINE__ << ": " #x << '\n'; return 1; } } while(0)

static const std::string kGap = EgcAssembly::kGapMarker;

static EgcMessage part(int msgId, int packetNo, int partNo, bool cont, const std::string& text)
{
    EgcMessage m;
    m.channelId = 1;
    m.messageId = msgId;
    m.packetNo = packetNo;
    m.part = partNo;
    m.continuation = cont;
    m.text = text;
    return m;
}

static int assemblyTests()
{
    // Consecutive parts join with nothing added: the split word reads whole.
    {
        EgcAssembly a;
        REQUIRE(a.add(1, 1, true, "NAVAREA XIV WARN"));
        REQUIRE(a.add(1, 2, false, "ING 304/26\n1. IN FORCE"));
        REQUIRE(a.text() == "NAVAREA XIV WARNING 304/26\n1. IN FORCE");
        REQUIRE(a.complete());
    }
    // Parts arriving out of order are put back in order.
    {
        EgcAssembly a;
        a.add(2, 2, false, "W\n2. CANCEL");
        a.add(1, 2, true, "ING 304/26\n");
        a.add(2, 1, true, "32.18S 162-44.80");
        a.add(1, 1, true, "NAVAREA XIV WARN");
        REQUIRE(a.text() == "NAVAREA XIV WARNING 304/26\n32.18S 162-44.80W\n2. CANCEL");
        REQUIRE(a.complete());
    }
    // A missing part shows once, however many parts are missing in a row.
    {
        EgcAssembly a;
        a.add(1, 1, true, "NAVAREA XIV WARN");
        a.add(3, 1, true, "32.18S 162-44.80");
        a.add(3, 2, false, "W\n2. CANCEL");
        REQUIRE(a.text() == "NAVAREA XIV WARN" + kGap + "32.18S 162-44.80W\n2. CANCEL");
        REQUIRE(!a.complete());
        // A repeat broadcast fills the gap.
        a.add(1, 2, true, "ING 304/26\n");
        REQUIRE(a.text() == "NAVAREA XIV WARNING 304/26\n" + kGap + "32.18S 162-44.80W\n2. CANCEL");
        a.add(2, 1, true, "1. FIRST ITEM ");
        a.add(2, 2, true, "OF THE WARNING\n");
        REQUIRE(a.text() == "NAVAREA XIV WARNING 304/26\n1. FIRST ITEM OF THE WARNING\n32.18S 162-44.80W\n2. CANCEL");
        REQUIRE(a.complete());
    }
    // A missing first part is shown too.
    {
        EgcAssembly a;
        a.add(1, 2, false, "ING 304/26");
        REQUIRE(a.text() == kGap + "ING 304/26");
    }
    // A part already held with the same text is a repeat and is ignored. With
    // different text it is reported as a conflict (EgcLog then starts a new
    // message rather than dropping it).
    {
        EgcAssembly a;
        a.add(1, 1, true, "NAVAREA XIV WARN");
        REQUIRE(!a.add(1, 1, true, "NAVAREA XIV WARN"));
        REQUIRE(!a.conflicts(1, 1, "NAVAREA XIV WARN"));
        REQUIRE(a.conflicts(1, 1, "SOMETHING ELSE.."));
        REQUIRE(!a.conflicts(1, 2, "SOMETHING ELSE.."));
        REQUIRE(a.text() == "NAVAREA XIV WARN");
    }
    // Out-of-range header values are refused.
    {
        EgcAssembly a;
        REQUIRE(!a.add(0, 1, true, "X"));
        REQUIRE(!a.add(256, 1, true, "X"));
        REQUIRE(!a.add(1, 3, true, "X"));
        REQUIRE(a.empty());
    }
    return 0;
}

static int logTests()
{
    // Packets of one message are joined without an added newline.
    {
        EgcLog log;
        log.add(part(304, 1, 1, true, "NAVAREA XIV WARN"), 1000);
        log.add(part(304, 1, 2, false, "ING 304/26"), 1001);
        auto s = log.snapshot();
        REQUIRE(s.size() == 1);
        REQUIRE(s[0].text == "NAVAREA XIV WARNING 304/26");
    }
    // A repeat broadcast within the hour adds nothing to a complete message.
    {
        EgcLog log;
        log.add(part(304, 1, 1, true, "NAVAREA XIV WARN"), 1000);
        log.add(part(304, 1, 2, false, "ING 304/26"), 1001);
        log.add(part(304, 1, 1, true, "NAVAREA XIV WARN"), 1360);
        log.add(part(304, 1, 2, false, "ING 304/26"), 1361);
        auto s = log.snapshot();
        REQUIRE(s.size() == 1);
        REQUIRE(s[0].text == "NAVAREA XIV WARNING 304/26");
    }
    // ...and fills a part the first broadcast lost.
    {
        EgcLog log;
        log.add(part(305, 1, 1, true, "NAVAREA XIV WARN"), 1000);
        log.add(part(305, 2, 2, false, "TEXT"), 1002);
        REQUIRE(log.snapshot()[0].text == "NAVAREA XIV WARN" + kGap + "TEXT");
        log.add(part(305, 1, 2, true, "ING 305/26 "), 1361);
        log.add(part(305, 2, 1, true, "WITH SOME MORE "), 1362);
        auto s = log.snapshot();
        REQUIRE(s.size() == 1);
        REQUIRE(s[0].text == "NAVAREA XIV WARNING 305/26 WITH SOME MORE TEXT");
    }
    // A message ID heard again after the hour starts a new message.
    {
        EgcLog log;
        log.add(part(306, 1, 2, false, "FIRST"), 1000);
        log.add(part(306, 1, 2, false, "SECOND"), 1000 + 3601);
        auto s = log.snapshot();
        REQUIRE(s.size() == 2);
        REQUIRE(s[0].text == kGap + "FIRST");
        REQUIRE(s[1].text == kGap + "SECOND");
    }
    // The same ID with different text in a part already held is another
    // message: kept as its own entry, never dropped. A later identical part
    // still finds the message it belongs to.
    {
        EgcLog log;
        log.add(part(309, 1, 1, true, "NAVAREA XIV WARN"), 1000);
        log.add(part(309, 1, 1, true, "NAVAREA II WARNI"), 1001);
        log.add(part(309, 1, 1, true, "NAVAREA XIV WARN"), 1002);
        auto s = log.snapshot();
        REQUIRE(s.size() == 2);
        REQUIRE(s[0].text == "NAVAREA XIV WARN");
        REQUIRE(s[1].text == "NAVAREA II WARNI");
    }
    // The same ID with another service or priority is another message.
    {
        EgcLog log;
        auto a = part(312, 1, 1, true, "SAFETY MESSAGE..");
        a.priority = "Safety";
        auto b = part(312, 1, 2, false, "DISTRESS RELAY");
        b.priority = "Distress";
        log.add(a, 1000);
        log.add(b, 1001);
        REQUIRE(log.snapshot().size() == 2);
    }
    // The same ID on another channel is another message.
    {
        EgcLog log;
        log.add(part(307, 1, 2, false, "A"), 1000);
        auto other = part(307, 1, 2, false, "B");
        other.channelId = 2;
        log.add(other, 1001);
        REQUIRE(log.snapshot().size() == 2);
    }
    // Packets without a packet number are appended as before.
    {
        EgcLog log;
        log.add(part(308, 0, 0, false, "LINE ONE"), 1000);
        log.add(part(308, 0, 0, false, "LINE TWO"), 1001);
        REQUIRE(log.snapshot()[0].text == "LINE ONE\nLINE TWO");
    }
    // changedSince returns the message that changed, not the newest one, and
    // nothing when a repeat changed nothing.
    {
        EgcLog log;
        uint64_t cursor = 0;
        log.add(part(310, 1, 1, true, "MESSAGE A PART 1"), 1000);
        log.add(part(311, 1, 1, true, "MESSAGE B PART 1"), 1001);
        auto first = log.changedSince(&cursor);
        REQUIRE(first.size() == 2);
        REQUIRE(first[0].messageId == 310 && first[1].messageId == 311);

        log.add(part(310, 1, 2, false, " AND PART 2"), 1002);
        auto second = log.changedSince(&cursor);
        REQUIRE(second.size() == 1);
        REQUIRE(second[0].messageId == 310);
        REQUIRE(second[0].text == "MESSAGE A PART 1 AND PART 2");

        log.add(part(310, 1, 2, false, " AND PART 2"), 1003);
        REQUIRE(log.changedSince(&cursor).empty());
        REQUIRE(log.count() == 4); // every packet still counts as received
    }
    return 0;
}

int main()
{
    if (assemblyTests() != 0) return 1;
    if (logTests() != 0) return 1;
    std::cout << "egc_assembly_selftest: all passed\n";
    return 0;
}
