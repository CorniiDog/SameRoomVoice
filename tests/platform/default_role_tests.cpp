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
    std::cout << "PASS: restore safety and restart preference\n";
}
