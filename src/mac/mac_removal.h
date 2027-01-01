// Thrown into the Trash, the app takes all of TapCorrect with it: the input
// method notices, gives the user their keyboard layout back, puts settings
// and learned words into the Trash too, and deletes itself.
#pragma once

namespace MacRemoval
{
    // Looks for the app every half minute from now on. Without an app that was
    // ever seen (a build put in place by hand) nothing is removed.
    void Watch();
}
