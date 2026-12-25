// reader_inputs.h defines inline font helpers that vary by test target.
#include "assets/assets.h"

namespace kobalt::test {
AssetBundle &readerAssets()
{
    // Only the staged fixture is immutable. Tests that replace files own
    // their own bundle and exercise the regular storage checks.
    static AssetBundle assets(QStringLiteral(KOBALT_TEST_ASSET_ROOT),
                              QStringLiteral(KOBALT_VERSION),
                              AssetBundle::Verification::UntilInvalidated);
    return assets;
}
} // namespace kobalt::test
