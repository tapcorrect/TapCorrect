# The registered DLL: small, rarely changed, starts the text service of the
# installed version (src/tip) and exchanges it after an update.
add_library(PredictiveInputTIP SHARED
    dllmain.cpp
    loader_module.h
    class_factory.cpp
    class_factory.h
    loader_service.cpp
    loader_service.h
    text_modules.cpp
    text_modules.h
    registration.cpp
    registration.h
    PredictiveInputTIP.def
    ../tip/guids.h
    ../common/module_contract.h
    ../common/module_version.h
    ../common/installed_module.h
    ../common/product.h
)

target_link_libraries(PredictiveInputTIP PRIVATE
    ole32
    oleaut32
    uuid
    advapi32
    user32
)

# Useless without it, also for "build.ps1 -Target PredictiveInputTIP".
add_dependencies(PredictiveInputTIP PredictiveInputText)
