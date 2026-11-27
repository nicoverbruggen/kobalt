// A stand-in for a NickelHook library: it defines and reads its own exported
// `NickelHook`, as nh.c reads the plugin descriptor. Built twice: as the
// reader core and as another mod.
__attribute__((visibility("default"))) int NickelHook = MODULE_DESCRIPTOR;

__attribute__((visibility("default"))) int moduleDescriptor(void)
{
    return NickelHook;
}
