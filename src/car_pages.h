// The Cars tab of the app: its pages, their rows, and what a press does. Nothing of the game in here.
#pragma once
#include <string>
#include <vector>

#include "family.h"
#include "garage_rules.h"

namespace car_pages {

struct Lost {  // cars a save has lost: the rows above the garages, none when nothing is missing
    std::string label, note, ask;  // to bring them back; no question: it can't be done
    std::string forget;            // the question
    struct Earlier { std::string when, what, note, ask; };
    std::vector<Earlier> earlier;  // lists to pick from, where the save has none: a page of their own
    int own() const { return label.empty() ? 0 : forget.empty() ? 1 : 2; }
    int rows() const { return own() + !earlier.empty(); }
};
struct Backup {  // the file, as the first page shows it
    std::string when;     // empty: there is none
    std::string wrong;    // why it can't be used
    int cars = 0;
    garages::Restore restore;
    Lost lost;
};
struct Do {
    enum What { nothing, move, backup, restore, bringLost, forgetLost, bringEarlier, reserve, release } what = nothing;
    uint32_t number = 0;  // of the car; bringEarlier: which list
    garages::Spot to;
};

class Pages {
public:
    // A press on a row. busy: something is being done, and only going back works.
    Do press(const garages::View&, const Backup&, int row, int key, bool busy);
    int rows(const garages::View&, const Backup&, family::Row* out, int room) const;
    std::string title(const garages::View&) const;  // empty on the first page
    int page() const { return page_; }    // another number for every page shown
    int focus() const { return focus_; }  // the row to start on
    bool first() const { return where_ == Where::garages; }
    void show(garages::Spot);  // the page of that garage, on that space
    void home();
    // The cars or garages may be other ones now: back to a page that there still is.
    void check(const garages::View&);
private:
    enum class Where { garages, spaces, toGarage, toSpace, earlier };
    static constexpr uint32_t kNone = 1;  // in place of a garage: the cars that have none
    void go(Where w, int focus) { where_ = w, focus_ = focus, page_++; }
    Where where_ = Where::garages;
    uint32_t garage_ = 0, to_ = 0, number_ = 0;
    int page_ = 1, focus_ = 0;
};

}  // namespace car_pages
