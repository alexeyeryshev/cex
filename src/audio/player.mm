#include "player.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"

#import <AVFAudio/AVFAudio.h>

@interface CexPlayerEnd : NSObject <AVAudioPlayerDelegate>
@property(copy) void (^ended)(void);
@end
@implementation CexPlayerEnd
- (void)audioPlayerDidFinishPlaying:(AVAudioPlayer *)player successfully:(BOOL)ok {
    if (self.ended) self.ended();
}
@end

namespace cex {

struct Player::Impl {
    AVAudioPlayer * player = nil;  // Only while it plays. It keeps the audio device.
    CexPlayerEnd *  end    = [CexPlayerEnd new];
};

Player::Player() : impl_(std::make_unique<Impl>()) {
    impl_->end.ended = ^{ stop(); };
}
Player::~Player() {
    impl_->end.ended = nil;
    [impl_->player stop];
}

Result<> Player::play(const std::string & path) {
    stop();
    NSError *       error  = nil;
    AVAudioPlayer * player = [[AVAudioPlayer alloc] initWithContentsOfURL:ns_url(path) error:&error];
    player.delegate        = impl_->end;
    if (![player play]) return fail("cannot play {}: {}", file_name(path), str(error));
    impl_->player = player;
    changed();
    return {};
}
void Player::stop() {
    if (!impl_->player) return;
    [impl_->player stop];
    impl_->player = nil;
    changed();
}
bool Player::playing() const { return impl_->player != nil; }

}  // namespace cex
