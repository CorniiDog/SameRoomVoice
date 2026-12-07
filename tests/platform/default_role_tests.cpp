#include "platform/windows/DefaultRolePolicy.hpp"
#include <iostream>
int main() {
    using srv::RestoreAction;
    for (bool known : {false,true})
        for (bool owned : {false,true})
            for (bool verified : {false,true})
                for (bool valid : {false,true}) {
                    auto expected = !known ? RestoreAction::ManualRecovery :
                        !owned ? RestoreAction::KeepCurrent :
                        verified && valid ? RestoreAction::RestorePrevious : RestoreAction::ManualRecovery;
                    if (srv::planRoleRestore(known,owned,verified,valid) != expected) return 1;
                }
    if (!srv::mayResumeRole(true,true,false,false) ||
        !srv::mayResumeRole(true,false,true,true) ||
        srv::mayResumeRole(true,false,true,false) ||
        srv::mayResumeRole(true,false,false,true) ||
        srv::mayResumeRole(false,true,true,true)) return 2;
    for (bool known : {false,true})
        for (bool unchanged : {false,true})
            for (bool cable : {false,true})
                for (bool prior : {false,true}) {
                    auto expected = !known ? RestoreAction::ManualRecovery :
                        unchanged || !cable ? RestoreAction::KeepCurrent :
                        prior ? RestoreAction::RestorePrevious : RestoreAction::ManualRecovery;
                    if (srv::planPlaybackRestore(known,unchanged,cable,prior) != expected) return 3;
                }
    std::cout << "PASS: restore safety, playback preservation and restart preference\n";
}
