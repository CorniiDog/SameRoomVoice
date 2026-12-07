#pragma once
namespace srv {
enum class RestoreAction { KeepCurrent, RestorePrevious, ManualRecovery };
constexpr RestoreAction planRoleRestore(bool known, bool owned, bool verified, bool validPrior) noexcept {
    if (!known) return RestoreAction::ManualRecovery;
    if (!owned) return RestoreAction::KeepCurrent;
    return verified && validPrior ? RestoreAction::RestorePrevious : RestoreAction::ManualRecovery;
}
constexpr RestoreAction planPlaybackRestore(bool known, bool unchanged,
    bool verifiedCable, bool validPrior) noexcept {
    if (!known) return RestoreAction::ManualRecovery;
    if (unchanged || !verifiedCable) return RestoreAction::KeepCurrent;
    return validPrior ? RestoreAction::RestorePrevious : RestoreAction::ManualRecovery;
}
constexpr bool mayResumeRole(bool known, bool prior, bool owned, bool activeJournal) noexcept {
    return known && (prior || (owned && activeJournal));
}
}
