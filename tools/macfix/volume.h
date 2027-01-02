// 볼륨 위·아래 버튼을 함께 누른 것을 알아낸다. 빠르게 이어서 눌러도 된다.
//
// 버튼을 직접 읽는 공개된 방법이 없어서 볼륨이 바뀌는 것을 지켜본다. 볼륨 조절은 그대로 되고, 위·아래를 한 번씩 누르면 원래 크기로 돌아온다.
// 볼륨이 최대이거나 0이면 한쪽 버튼은 값을 바꾸지 못해 첫 번째에는 놓칠 수 있다. 이때 한 칸 움직이므로 다시 누르면 열린다.
// 시뮬레이터에서는 볼륨이 바뀌어도 알림이 오지 않는다.
#import <AVFoundation/AVFoundation.h>

static const NSTimeInterval kPairTime = 0.5;

@interface GKVolumeButtons : NSObject
@end
@implementation GKVolumeButtons {
    float _volume;
    int _last; // 1 위, -1 아래
    BOOL _alone; // 마지막으로 누른 것이 그 앞의 것과 이어지지 않았다
    CFTimeInterval _time;
}
- (void)start {
    AVAudioSession *session = AVAudioSession.sharedInstance;
    _volume = session.outputVolume;
    [session addObserver:self forKeyPath:@"outputVolume" options:NSKeyValueObservingOptionNew context:NULL];
}
- (void)observeValueForKeyPath:(__unused NSString *)path ofObject:(__unused id)object change:(NSDictionary *)change context:(__unused void *)context {
    float now = [change[NSKeyValueChangeNewKey] floatValue];
    CFTimeInterval time = CACurrentMediaTime();
    dispatch_async(dispatch_get_main_queue(), ^{ [self moved:now at:time]; });
}
- (void)moved:(float)now at:(CFTimeInterval)time {
    if (now == _volume) return;
    int direction = now > _volume ? 1 : -1;
    BOOL soon = time - _time < kPairTime;
    // 소리를 여러 칸 올렸다가 바로 한 칸 내리는 것과 헷갈리지 않게, 따로 떨어진 위·아래 한 쌍만 받는다.
    BOOL pair = soon && _alone && direction == -_last;
    _volume = now;
    _time = time;
    _last = direction;
    _alone = !soon;
    if (pair && UIApplication.sharedApplication.applicationState == UIApplicationStateActive) togglePanel();
}
@end

static void startVolumeButtons(void) {
    static GKVolumeButtons *buttons;
    if (NSProcessInfo.processInfo.isiOSAppOnMac) return;
    buttons = [GKVolumeButtons new];
    [buttons start];
}
