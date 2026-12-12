# Sourced by the Kindle build and firmware checks.
target=${KOBALT_KINDLE_TARGET:-kindle}
case "$target" in
    kindle)
        abi=hard-float
        interpreter=/lib/ld-linux-armhf.so.3
        runtime_abi=kindle-armhf
        firmware=update_kindle_all_new_paperwhite_11th_5.19.2.bin
        firmware_sha=64ddcbae52f0009b5d3f9974d93610db7f26a8787c895c55f413127af474b987
        firmware_size=361949776
        firmware_release=040-juno_1902_malbec_bellatrix-467076
        loader_sha=8b36a28d91b6fdb20849869b13befeb0cf1024001c1a4e439189bd73dddf8b4b
        libc_sha=8357e99917260277a1c137383a4edbdc5bcb4318464cb1f5a2096533aff3b2d9
        cpu=cortex-a7
        ;;
    kindle-softfp)
        abi=soft-float
        interpreter=/lib/ld-linux.so.3
        runtime_abi=kindle-softfp
        firmware=update_kindle_all_new_paperwhite_5.16.2.1.1.bin
        firmware_sha=e72dc88dc1b61406d0ef2c3ab65604a1e257eba3e140e8e02ba10737a808d869
        firmware_size=270243071
        firmware_release=002-juno_16020101_muscat_wario-409747
        loader_sha=117de64bdc41e8371b420dae74a821aa3d9e9d02dfcc3f27c76cb948073cece1
        libc_sha=1338645be2267bff9061746d1a477cc6e036b272d230c199725e392d9300748d
        cpu=cortex-a9
        ;;
    *) echo "Unknown Kindle target: $target" >&2; exit 2 ;;
esac
