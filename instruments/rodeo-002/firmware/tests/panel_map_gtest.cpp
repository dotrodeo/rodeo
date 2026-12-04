// The Rev B panel map: every pot, and every encoder, in chain order
// (common/panel_map.h).

#include "gtest/gtest.h"

#include "panel_map.h"
#include "ui.h"

using namespace rodeo002;

namespace
{
PanelMap Map(std::initializer_list<uint8_t> kinds)
{
    uint8_t k[16], s[16];
    int     n = 0;
    for(uint8_t kind : kinds)
    {
        k[n] = kind;
        s[n] = sat_kind_slots(kind);
        n++;
    }
    return MapPanel(k, s, n);
}
} // namespace

TEST(PanelMap, FullPanelIsFourPotBanksAndTwoEncoderBanks)
{
    const PanelMap m = Map({SAT_KIND_POT_BANK_4, SAT_KIND_POT_BANK_4, SAT_KIND_ENC_BANK_4,
                            SAT_KIND_POT_BANK_4, SAT_KIND_POT_BANK_4, SAT_KIND_ENC_BANK_4});
    EXPECT_TRUE(m.Complete());
    // Pot banks are rows, in chain order, whatever sits between them.
    EXPECT_EQ(m.pot[0].sat, 0);
    EXPECT_EQ(m.pot[3].sat, 0);
    EXPECT_EQ(m.pot[3].slot, 3);
    EXPECT_EQ(m.pot[4].sat, 1);
    EXPECT_EQ(m.pot[8].sat, 3);
    EXPECT_EQ(m.pot[15].sat, 4);
    EXPECT_EQ(m.pot[15].slot, 3);
    // Encoder bank 1 is the slot column; bank 2's first two are NAV then MAIN.
    for(int e = 0; e < 4; e++)
    {
        EXPECT_EQ(m.enc[e].sat, 2);
        EXPECT_EQ(m.enc[e].slot, e);
    }
    EXPECT_EQ(m.enc[Ui::kNavEncoder].sat, 5);
    EXPECT_EQ(m.enc[Ui::kNavEncoder].slot, 0);
    EXPECT_EQ(m.enc[Ui::kMainEncoder].sat, 5);
    EXPECT_EQ(m.enc[Ui::kMainEncoder].slot, 1);
}

TEST(PanelMap, SingleEncodersCanBeNavAndMain)
{
    const PanelMap m = Map({SAT_KIND_ENC_BANK_4, SAT_KIND_ENCODER, SAT_KIND_ENCODER});
    EXPECT_EQ(m.EncodersFound(), 6);
    EXPECT_EQ(m.enc[Ui::kNavEncoder].sat, 1);
    EXPECT_EQ(m.enc[Ui::kMainEncoder].sat, 2);
    EXPECT_EQ(m.PotsFound(), 0);
    EXPECT_FALSE(m.Complete());
}

TEST(PanelMap, SinglePotsFillInRowOrder)
{
    const PanelMap m = Map({SAT_KIND_POT_BANK_4, SAT_KIND_POT, SAT_KIND_POT});
    EXPECT_EQ(m.PotsFound(), 6);
    EXPECT_EQ(m.pot[4].sat, 1);
    EXPECT_EQ(m.pot[5].sat, 2);
    EXPECT_FALSE(m.pot[6].Present());
}

TEST(PanelMap, OtherBoardsAreSkippedAndExtrasIgnored)
{
    const PanelMap m
        = Map({SAT_KIND_BUTTON_BANK_4, SAT_KIND_ENC_BANK_4, SAT_KIND_SWITCH, SAT_KIND_ENC_BANK_4,
               SAT_KIND_ENC_BANK_4, SAT_KIND_POT_BANK_4, SAT_KIND_POT_BANK_4, SAT_KIND_POT_BANK_4,
               SAT_KIND_POT_BANK_4, SAT_KIND_POT_BANK_4});
    EXPECT_TRUE(m.Complete());
    EXPECT_EQ(m.enc[0].sat, 1);
    EXPECT_EQ(m.enc[Ui::kNavEncoder].sat, 3);
    EXPECT_EQ(m.pot[0].sat, 5);
    EXPECT_EQ(m.pot[15].sat, 8); // the fifth pot bank is spare
}

TEST(PanelMap, EmptyChainMapsNothing)
{
    const PanelMap m = MapPanel(nullptr, nullptr, 0);
    EXPECT_EQ(m.PotsFound(), 0);
    EXPECT_EQ(m.EncodersFound(), 0);
}
