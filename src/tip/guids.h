// Stable identifiers for the PredictiveInput text service.
// Generated once; must never change after first public registration,
// or existing installs will orphan their registry entries.
#pragma once

#include <initguid.h>

// CLSID of the text service COM object. Registered under the speech
// category, not as a keyboard - see registration.cpp.
// {E5007226-A15A-4617-8A76-10D3A5C06A99}
DEFINE_GUID(CLSID_PredictiveInputTextService,
    0xe5007226, 0xa15a, 0x4617, 0x8a, 0x76, 0x10, 0xd3, 0xa5, 0xc0, 0x6a, 0x99);

// TSF language profile GUID (LANGID 0xFFFF - every language).
// {0CFFC643-6B0D-401C-A896-681C59C25B79}
DEFINE_GUID(GUID_PredictiveInputProfile,
    0x0cffc643, 0x6b0d, 0x401c, 0xa8, 0x96, 0x68, 0x1c, 0x59, 0xc2, 0x5b, 0x79);

// Reserved for future use (display attribute for inline autocorrect marking).
// {0835DF42-EB27-47D9-BDD5-FD9F81D84166}
DEFINE_GUID(GUID_PredictiveInputDisplayAttribute,
    0x0835df42, 0xeb27, 0x47d9, 0xbd, 0xd5, 0xfd, 0x9f, 0x81, 0xd8, 0x41, 0x66);

// The identifiers this text service used while it was still a keyboard
// TIP that had to be picked via Win+Space. Only used to
// remove that old registration when registering the current one (see
// RemoveLegacyKeyboardRegistration in registration.cpp), so a machine that
// had the old build installed doesn't keep a dead "Autocorrect (all
// languages)" entry in its keyboard list.
// {1D429F9E-276A-4A4B-9D63-0C3373360560}
DEFINE_GUID(CLSID_LegacyKeyboardTextService,
    0x1d429f9e, 0x276a, 0x4a4b, 0x9d, 0x63, 0x0c, 0x33, 0x73, 0x36, 0x05, 0x60);

// {F422C6B9-2104-49C9-9725-ACE34A274FB9}
DEFINE_GUID(GUID_LegacyKeyboardProfile,
    0xf422c6b9, 0x2104, 0x49c9, 0x97, 0x25, 0xac, 0xe3, 0x4a, 0x27, 0x4f, 0xb9);
