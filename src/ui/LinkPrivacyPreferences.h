#pragma once
#include <GroupView.h>
#include <Messenger.h>

class BButton;
class BCheckBox;
class BStringView;

namespace summit {

// Preferences › Privacy › Links and network (#324, #325, #326, #327):
// tracking parameters, tracking redirects (and AMP pages), bounce trackers,
// Global Privacy Control and network state partitioning. Changes go to the
// application as kPreferencesChanged ("remove_tracking_parameters",
// "skip_tracking_redirects", "skip_amp", "forget_bounce_trackers",
// "global_privacy_control", "partition_network_state"); ShowState() takes
// them back from kPreferencesState, with "link_privacy_rules" (the rules
// loaded) and "link_privacy_updated" (when the lists were last updated).
class LinkPrivacyPreferences : public BGroupView {
public:
    explicit LinkPrivacyPreferences(BMessenger owner);
    void AttachedToWindow() override;
    void MessageReceived(BMessage*) override;
    void ShowState(const BMessage& state);

private:
    BMessenger fOwner;
    BCheckBox* fParameters = nullptr;
    BCheckBox* fRedirects = nullptr;
    BCheckBox* fAMP = nullptr;
    BCheckBox* fBounces = nullptr;
    BCheckBox* fGPC = nullptr;
    BCheckBox* fPartition = nullptr;
    BStringView* fStatus = nullptr;
    BButton* fUpdate = nullptr;
};

} // namespace summit
