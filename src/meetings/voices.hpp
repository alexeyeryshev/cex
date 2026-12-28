// The names of the remote voices.
//
// A call app such as Slack shows who is in the call and who speaks. Another module looks at its window some times each
// second and gives each look to `Meetings::look`. A line gets a name only if the looks during this line leave no doubt.
// The looks stay in memory. Only the names go to the manifest.
#pragma once
#include "../base/clock.hpp"
#include "meeting.hpp"

namespace cex {

// What the window of a call app showed at one moment.
struct CallLook {
    struct Person {
        std::string id, name;      // The id is from the call app. The name can be empty.
        bool        self = false;  // The user of this Mac.
    };
    std::vector<Person>       people;          // Empty: no window shows a call.
    std::string               speaker;         // The id of the only person who speaks, or empty.
    bool                      certain = true;  // False: two windows show a call, or the app did not answer in time.
    Clock::time_point         at{};
    std::chrono::milliseconds took{};          // The time that the app needed for the answer.
};

class MeetingVoices {
  public:
    void add(const CallLook & look, int64_t at_ms);
    // Gives a speaker to the lines of the system track, and adds the people to the meeting. True: something changed.
    bool name(Meeting & m, std::span<MeetingLine> lines);

  private:
    struct Person {
        CallLook::Person shown;
        std::string      speaker;  // The id in the meeting, after the first line of this person.
    };
    struct Moment {
        int64_t at_ms = 0;
        int     who   = 0;  // Who speaks: an index in `people_`, or `kNobody` or `kDoubt`. The user counts as nobody.
    };
    static constexpr int kNobody = -1, kDoubt = -2;

    [[nodiscard]] int speaker_of(const MeetingLine & line) const;
    void              bind(Meeting & m, Person & person, const std::string & old);

    std::vector<Person> people_;
    std::vector<Moment> moments_;  // In the order of time, 16 bytes for each look.
};

}  // namespace cex
