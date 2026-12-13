/* The component's description. Laid out by hand: ComponentResource, then ComponentResourceExtension and
 * one ComponentPlatformInfo (Components.h). 'sdev' 'iBkS' 'TPsn'. */
data 'thng' (128, "iBook Sound", purgeable) {
    $"73646576" $"69426B53" $"5450736E"     /* type, subtype, manufacturer */
    $"80000000" $"00000000"                 /* wants the register message; mask */
    $"00000000" $"0000"                     /* no 68K code: PowerPC only, see below */
    $"53545220" $"0080"                     /* name: 'STR ' 128 */
    $"00000000" $"0000"                     /* no info string */
    $"49434F4E" $"0080"                     /* icon: 'ICON' 128 (icons.r) */
    $"00020000"                             /* version */
    $"00000008"                             /* componentHasMultiplePlatforms */
    $"0080"                                 /* icon family 128 (icons.r) */
    $"00000001"                             /* one platform: */
    $"80000000" $"50504363" $"0080" $"0002" /* flags, 'PPCc' 128, PowerPC */
};

data 'STR ' (128, purgeable) {
    $"0E" "iBook Speakers"
};

data 'vers' (1) {
    $"01006002" $"0000"                     /* 1.0b2 */
    $"05" "1.0b2"
    $"29" "1.0b2, sound output for the iBook G4 2005"
};

data 'PPCc' (128, sysheap, locked) {
    $$read("iBookSound.pef")
};
