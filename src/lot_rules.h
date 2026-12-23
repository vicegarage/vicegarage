// The rules of the parking lots: which are on sale, and which one a car goes to. No game calls here.
#pragma once
#include <cstdint>

namespace lots {

constexpr int kLots = 4;  // 0, 1, 2: the lots by the second, third and fourth home; 3: Pegassi Tower, by the fifth

// The furthest home the player owns, 2 to 5 (ownsHome is indexed by that number). 0: none of them.
int homeReached(const bool (&ownsHome)[6]);
// That home once it can be trusted: the same for 3 seconds of play since the save was loaded. Until then 0, as right after
// loading the game still lists the homes of the save before.
class HomeGate {
public:
    void saveLoaded() { since_ = 0, settled_ = false; }
    int ask(uint64_t nowMs, bool playing, int home);
    bool settled() const { return settled_; }  // whether the last answer is certain, also when it was 0: none of the homes with a lot
private:
    uint64_t since_ = 0;
    int home_ = 0;
    bool settled_ = false;
};
// A lot is for sale from its own home on, also after the story has taken that home away again.
bool onSale(int lot, int home);
// A lot's icon on the map, as the game has them for its own garages.
enum class Icon { none, forSale, owned };
constexpr Icon iconFor(bool owned, bool onSale) { return owned ? Icon::owned : onSale ? Icon::forSale : Icon::none; }

// Which lot gets cars first.
struct Order { int lot[kLots]; };
constexpr Order kHighestFirst{{3, 2, 1, 0}};
// The player chose that lot: it is number 1 from now on, and the others keep their order behind it.
Order first(const Order&, int lot);
// The player has just got that lot: number 1 when it is the highest of those owned, otherwise behind all higher ones.
Order bought(const Order&, const bool (&owned)[kLots], int lot);
// 1 gets cars first. 0: not owned.
int rankOf(const Order&, const bool (&owned)[kLots], int lot);

constexpr uint32_t kMostDollars = 10000000;
// The next price up (way 1) or down (-1) in the menu: round numbers, in bigger steps the higher it is.
uint32_t otherPrice(uint32_t dollars, int way);
// Where a price stands on the app's slider, 0..10: by the steps of otherPrice from 0 up to kMostDollars.
int32_t pricePlace(uint32_t dollars);

// The first owned lot in the order with room. -1: none, so the car goes to a garage of the game's own.
int chooseLot(const Order&, const bool (&owned)[kLots], const int (&freeSpaces)[kLots]);
// Where the car in use goes when another is ordered from a lot. That same lot: the two change places.
// drivenOut: it was not ordered, the player drives it out of there. Then they always do, wherever the order would send it.
int putAway(const Order&, const bool (&owned)[kLots], const int (&freeSpaces)[kLots], int orderedFrom, bool drivenOut = false);
// Whether a stored car the player got into is being driven away, and not only moved in its space.
bool drivenOff(float metresFromItsSpace);

}  // namespace lots
