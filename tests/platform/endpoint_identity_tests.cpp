#include "platform/windows/EndpointIdentity.hpp"
#include <iostream>
int main() {
    using srv::CableKind;
    using srv::classifyCableHardwareId;
    using srv::classifyCableLabels;
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) { std::cerr << name << '\n'; ++failures; }
    };
    check(classifyCableHardwareId("VBAudioVACWDM") == CableKind::Base, "base hardware");
    check(classifyCableHardwareId("root\\vbaudiovacwdm") == CableKind::Base, "root hardware");
    check(classifyCableHardwareId("VBAudioVACAWDM") == CableKind::Other, "variant hardware");
    check(classifyCableHardwareId("VBAudioVACWDM-other") == CableKind::None, "not a substring");
    check(classifyCableLabels("VB-Audio Virtual Cable", "CABLE Input (VB-Audio Virtual Cable)", true) == CableKind::Base, "base playback");
    check(classifyCableLabels("VB-Audio Virtual Cable", "CABLE Output", false) == CableKind::Base, "base recording");
    check(classifyCableLabels("VB-Audio Virtual Cable", "CABLE Output", true) != CableKind::Base, "wrong direction");
    check(classifyCableLabels("Realtek Audio", "CABLE Input", true) != CableKind::Base, "renamed speaker");
    check(classifyCableLabels("VB-Audio Cable A", "CABLE-A Input", true) != CableKind::Base, "variant");
    check(classifyCableLabels("USB Audio", "Microphone", false) == CableKind::None, "normal microphone");
    check(srv::standardCableEndpoint("CABLE Input (VB-Audio Virtual Cable)", true), "observed standard playback");
    check(!srv::standardCableEndpoint("CABLE In 16ch (VB-Audio Virtual Cable)", true), "observed auxiliary playback must not be selected");
    check(!srv::standardCableEndpoint("CABLE Output (VB-Audio Virtual Cable)", true), "capture is not render");
    return failures ? 1 : 0;
}
