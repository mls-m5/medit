#include "script/ienvironment.h"
#include "core/coreenvironment.h"

IFileSystem &IEnvironment::fileSystem() {
    return core().fileSystem();
}
