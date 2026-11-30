#pragma once
#include <cstdint>
#include <string_view>

namespace espos::creator::detail {
// Exact pre-native-only generated templates. Normalize CRLF only before
// matching; ownership and concurrent-edit fingerprints remain byte exact.
// INI variants cover the stock processor/profile/FAT/display combinations.
inline bool legacyBuildIntegration(std::string_view path, std::uint64_t hash)
{
    if (path == "boards/espos-crowpanel-p4.json") {
        switch (hash) {
        case 0x7b763c328823446cull:
            return true;
        default: return false;
        }
    }
    if (path == "pioarduino.lock.json") {
        switch (hash) {
        case 0x30738f2f05493e3full:
            return true;
        default: return false;
        }
    }
    if (path == "platformio.ini") {
        switch (hash) {
        case 0x0150ac3f0ba5c879ull:
        case 0x0174ac518585741aull:
        case 0x01c89a34fca8cf8dull:
        case 0x03ff199efbed1148ull:
        case 0x07fec662110bf536ull:
        case 0x09f2b1b6e2d7a1e2ull:
        case 0x0b75ed4aa2a3673bull:
        case 0x0bf1b30025a33976ull:
        case 0x0c593e643e684c59ull:
        case 0x0de3e45b0f1cd48dull:
        case 0x0ea045521528d513ull:
        case 0x0edf7737a71a32acull:
        case 0x0f179d9e5c18df43ull:
        case 0x0f523a3f359151d0ull:
        case 0x1338647fe6978072ull:
        case 0x16f97a795bd75a26ull:
        case 0x18aedb8c311d6c54ull:
        case 0x19818f5d455d6b41ull:
        case 0x1ca744cfd52273bdull:
        case 0x1d305fa9cd281738ull:
        case 0x1d43a1444cb776b8ull:
        case 0x1e25b23e1249a1baull:
        case 0x1ea78d1abf969e35ull:
        case 0x1f309d7272a2e2e6ull:
        case 0x1f79ac1661234bb1ull:
        case 0x1fe912c0a0357090ull:
        case 0x213d44cd9e905d45ull:
        case 0x244de8ae87829bccull:
        case 0x26e68a2060f2fffbull:
        case 0x271b48f0f17c149cull:
        case 0x2aff56701568a07aull:
        case 0x2bea3e0fc30f9f4eull:
        case 0x2bf9b8860e44b43aull:
        case 0x2cdf9cf0b1096f94ull:
        case 0x2decfa53cd466b91ull:
        case 0x2f8faeb9b2535c0eull:
        case 0x31002cdfdc2392c2ull:
        case 0x3147f08b08ba8577ull:
        case 0x323f566806553c65ull:
        case 0x32e3a830073772e5ull:
        case 0x3351bf6874225a85ull:
        case 0x34c934effe6db721ull:
        case 0x375d4e42043a5790ull:
        case 0x379a9b8ffd7e520full:
        case 0x3982ecd7f6d947e3ull:
        case 0x3d8b11c963e574b9ull:
        case 0x3e7b7a05fa72e3aeull:
        case 0x406995c2853f788bull:
        case 0x40ccea886e89a50aull:
        case 0x43565ab5f2f7109dull:
        case 0x43d883b76ba5fec7ull:
        case 0x4413580650bb0cccull:
        case 0x46598192ec4a5b84ull:
        case 0x483ad0f16468ad1dull:
        case 0x4b153ddf1947ba16ull:
        case 0x4c8aa0d03c805ac8ull:
        case 0x4f67aad87cffdc98ull:
        case 0x4fb941767c447ae9ull:
        case 0x502302b2ad94cb48ull:
        case 0x50c4e3d24a60e6b9ull:
        case 0x5162e412286bfb60ull:
        case 0x532a7ab6a75da493ull:
        case 0x53f8aa1e11e52e95ull:
        case 0x56e8cf73e05ade4eull:
        case 0x576f8302f1e8d2adull:
        case 0x57e7a5f0f9d4cdb1ull:
        case 0x580e99981d94a252ull:
        case 0x5bc7e092febeb9c7ull:
        case 0x5d89fce7c9a29138ull:
        case 0x5dd7adaba5eb0e58ull:
        case 0x5f94300809ce745aull:
        case 0x5f992bcd2c7e9fc0ull:
        case 0x600e1e6636301847ull:
        case 0x61c7a4efb02ed13dull:
        case 0x6423e300899a3f57ull:
        case 0x659b9f62867c30f8ull:
        case 0x6752c734c20f98e9ull:
        case 0x687c403eb38b2c77ull:
        case 0x69dbe34db9638300ull:
        case 0x6b8776bad016464cull:
        case 0x6c0c4e836c31ba93ull:
        case 0x6c8f284439b30065ull:
        case 0x6ca6e730c7ad7062ull:
        case 0x6d157e92be484a9bull:
        case 0x6e66a578d8c2a6d8ull:
        case 0x6ed038ad30b6bcefull:
        case 0x72dfa3bacc91e826ull:
        case 0x75055e484bd570d6ull:
        case 0x75e9ab320b2b1616ull:
        case 0x766e1ffc824bdbedull:
        case 0x769fcb4951e39cbeull:
        case 0x770c1d61c3655f46ull:
        case 0x77cda1674a8b6923ull:
        case 0x797556627fe5b2e7ull:
        case 0x7b4cc07393592336ull:
        case 0x7df3e412eb1e6981ull:
        case 0x7e10bb318a9c2162ull:
        case 0x7e4c0788639480bdull:
        case 0x7e642812cf62fc82ull:
        case 0x7f5e022923632bffull:
        case 0x7fcd70c96b3a88b6ull:
        case 0x804f1bc1a3fe37bcull:
        case 0x80c018a3d0ba4c77ull:
        case 0x81ac7044d6c12293ull:
        case 0x825a7d8df9b69e6cull:
        case 0x829faeff7faae2dfull:
        case 0x82d26a2f194d839cull:
        case 0x83dcd30e08f4658bull:
        case 0x8468529345a86c60ull:
        case 0x8555b8067f5e8203ull:
        case 0x85992d2ea880e8a2ull:
        case 0x86170a8c95301ad7ull:
        case 0x8643defeef64944full:
        case 0x87e1ec24bd67de3dull:
        case 0x8aa0ef9a6bab7c36ull:
        case 0x8b9eff285bc48be5ull:
        case 0x8eb4e66932a6ec1dull:
        case 0x8edb34019758c0c9ull:
        case 0x8f896429b5d04e66ull:
        case 0x9213d00b79574a71ull:
        case 0x9398b88b273349c3ull:
        case 0x95d8faab950e8acdull:
        case 0x9a16a98a4d92554eull:
        case 0x9c1ba24a9f61efc4ull:
        case 0x9efd6c4d6c2c5e09ull:
        case 0x9fbf4b0919de2c73ull:
        case 0xa17b5244dab4ecfaull:
        case 0xa2f8fd949618d43aull:
        case 0xa3ff823e7e1d5d94ull:
        case 0xa404ae4e86dd6006ull:
        case 0xa4e73deb67cbd599ull:
        case 0xa51aef3138acfa77ull:
        case 0xa55b4971b4eaea30ull:
        case 0xa6bcbfeb052a323aull:
        case 0xa87ebfc2607aa05dull:
        case 0xa8f89c6874c1566full:
        case 0xaad8b217e4c5d076ull:
        case 0xaae45e437f978da7ull:
        case 0xac0c0be9712e64c4ull:
        case 0xac8b62aeeef12a79ull:
        case 0xae4a3f22fc52f089ull:
        case 0xb026ee7b7e43edf0ull:
        case 0xb1f8041e5957e780ull:
        case 0xb22042cf5974629eull:
        case 0xb2760297e65b2441ull:
        case 0xb2e0c5aad7deafaaull:
        case 0xb32f1e81d157ec19ull:
        case 0xb56a2e34be7bb7bdull:
        case 0xb6a8770cc5d2a409ull:
        case 0xb8120b43d3d63323ull:
        case 0xb8a25e824cadb184ull:
        case 0xbfaeaa9a4e0ca6aeull:
        case 0xc1725399db7bfd8dull:
        case 0xc23c3ef8de688470ull:
        case 0xc249722a34c506f4ull:
        case 0xc81bb9c48820d566ull:
        case 0xc933303d2ba46522ull:
        case 0xc978d81829fe9ae9ull:
        case 0xca2eb2f424419cb1ull:
        case 0xcb202dfb1f349c85ull:
        case 0xcb96b440f335a601ull:
        case 0xcc4e9b1fc9359276ull:
        case 0xcd3e93f635a01643ull:
        case 0xcd5510543407c497ull:
        case 0xcd8fbc9e6865dee5ull:
        case 0xd146b442426bdb6bull:
        case 0xd1aa3bd6d0fdddc0ull:
        case 0xd1fab05b0f6679f2ull:
        case 0xd3f1835c5f9c72d3ull:
        case 0xd3f7091a3dfb0bc2ull:
        case 0xd5a7e751143d35e1ull:
        case 0xd96fa2637829629bull:
        case 0xdc448dc5606b61c9ull:
        case 0xde8c9318950464c0ull:
        case 0xdf1248c71cf4d818ull:
        case 0xdf2415a69d23b2feull:
        case 0xdfca2d563b69bf9cull:
        case 0xdfe9aa2afca6730aull:
        case 0xe1df74a8ecdc40b7ull:
        case 0xe46be7738615b806ull:
        case 0xe5d111ebf2aefb6cull:
        case 0xe5d8e5d9a4245eebull:
        case 0xe5dfd4eec23d661cull:
        case 0xe5e7dae203047a51ull:
        case 0xe6bf9131c28701ceull:
        case 0xe73ad3d28840b6e3ull:
        case 0xe7419cc2bea8a65aull:
        case 0xe8e11466a88aee0bull:
        case 0xe8fac72a475479fbull:
        case 0xe93d5a6cf7166626ull:
        case 0xe972a87e19624afbull:
        case 0xea94a323737228beull:
        case 0xece7411f28a7ef87ull:
        case 0xee10ab91f0d7c808ull:
        case 0xf0b81bf63eae67c2ull:
        case 0xf0f30629ec34d1a0ull:
        case 0xf0f4c077aef05a03ull:
        case 0xf360737edb43ca54ull:
        case 0xf3a2e375f9bc9f8eull:
        case 0xf3fc8bff2762abafull:
        case 0xf619c0fc55357d44ull:
        case 0xf7064bfdcb986a0dull:
        case 0xfa7a96fe974a62e8ull:
        case 0xfb09da1aad18995cull:
        case 0xfdfec933e97d01e8ull:
        case 0xfe388a0db0a834d4ull:
        case 0xfe83729f629c48e6ull:
            return true;
        default: return false;
        }
    }
    if (path == "tools/platformio/ensure_yaml.py") {
        switch (hash) {
        case 0x50f15c8751402e29ull:
        case 0x95d816c194726935ull:
        case 0x9fae415dd1879c3eull:
            return true;
        default: return false;
        }
    }
    if (path == "tools/platformio/fat_image.py") {
        switch (hash) {
        case 0x87b3f6eb1ce01b4aull:
            return true;
        default: return false;
        }
    }
    if (path == "tools/setup_pioarduino.py") {
        switch (hash) {
        case 0x176c7afd8c8cec18ull:
            return true;
        default: return false;
        }
    }
    return false;
}
}
