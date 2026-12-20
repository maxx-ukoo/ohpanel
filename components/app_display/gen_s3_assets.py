import sys, os
bin_path = "@S3_BIN_ABS@"
asm_path = "@S3_ASM_ABS@"
print('Generating', asm_path, 'from', bin_path, file=sys.stderr)
with open(bin_path, 'rb') as f:
    data = f.read()
out = bytearray(data)
with open(asm_path, 'w') as f:
    f.write('/* Data converted from components/app_display/src/s3_assets.bin */\n')
    f.write('.data\n')
    f.write('#if !defined (__APPLE__) && !defined (__linux__)\n')
    f.write('.section .rodata.embedded\n')
    f.write('#endif\n')
    f.write('.global s3_assets_bin\n')
    f.write('.global _binary_s3_assets_bin_start\n')
    f.write('.global _binary_s3_assets_bin_end\n')
    f.write('.global s3_assets_bin_length\n')
    f.write('s3_assets_bin:\n')
    f.write('_binary_s3_assets_bin_start:\n')
    for i in range(0, len(out), 16):
        chunk = out[i:i+16]
        hex_bytes = ', '.join('0x{:02x}'.format(b) for b in chunk)
        f.write('    .byte ' + hex_bytes + '\n')
    f.write('_binary_s3_assets_bin_end:\n')
    f.write('.set s3_assets_bin_length, {}\n'.format(len(out)))
print('Done', file=sys.stderr)
