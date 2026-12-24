#include "Pins.h"

namespace Pins {

    namespace Buttons {
        int buttonEnter = 12;
    }

    namespace MOTOR {
        int A = 46;  // MTR1
        int B = 45;  // MTR2
    }

    void setButtonSwapped(bool swapped) {
        Buttons::buttonEnter = swapped ? 46 : 12;
        MOTOR::A = swapped ? 12 : 46;
    }

    bool isButtonSwapped() { return Buttons::buttonEnter == 46; }

}
