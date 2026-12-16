//! Decompressor for the backwards LZ77 ("BLZ") used on ExeFS `.code`
//! when the exheader's CompressExefsCode flag is set.
//!
//! The compressed data is read from the end towards the start. The last
//! 8 bytes are a footer:
//!   u32 at len-8: bits 24..32 = footer length, bits 0..24 = compressed region size
//!   u32 at len-4: extra bytes the output grows by

pub fn decompress(input: &[u8]) -> Result<Vec<u8>, String> {
    const MAX_DECOMPRESSED: usize = 64 * 1024 * 1024;
    if input.len() < 8 {
        return Err("BLZ input shorter than its footer".into());
    }
    let len = input.len();
    let info = u32::from_le_bytes(input[len - 8..len - 4].try_into().unwrap());
    let extra = u32::from_le_bytes(input[len - 4..].try_into().unwrap()) as usize;

    let footer_len = (info >> 24) as usize;
    let region_len = (info & 0x00FF_FFFF) as usize;
    if footer_len < 8 || footer_len > len || region_len > len {
        return Err("BLZ footer points outside the input".into());
    }

    let out_len = len
        .checked_add(extra)
        .ok_or("BLZ output size overflow")?;
    if out_len > MAX_DECOMPRESSED {
        return Err(format!("BLZ output size too large ({out_len} bytes)"));
    }
    let mut out = vec![0u8; out_len];
    out[..len].copy_from_slice(input);

    let mut src = len - footer_len;
    let stop = len - region_len;
    let mut dst = out_len;

    while src > stop {
        src -= 1;
        let mut control = input[src];
        for _ in 0..8 {
            if src <= stop {
                break;
            }
            if control & 0x80 != 0 {
                if src < stop + 2 {
                    return Err("BLZ back-reference truncated".into());
                }
                src -= 2;
                let pair = u16::from_le_bytes([input[src], input[src + 1]]) as usize;
                let count = ((pair >> 12) & 0xF) + 3;
                let offset = (pair & 0x0FFF) + 2;
                if dst < count {
                    return Err("BLZ output underflow".into());
                }
                for _ in 0..count {
                    let from = dst.checked_add(offset).ok_or("BLZ back-reference overflow")?;
                    if from >= out_len {
                        return Err("BLZ back-reference past end of output".into());
                    }
                    dst -= 1;
                    out[dst] = out[from];
                }
            } else {
                if dst == 0 {
                    return Err("BLZ output underflow".into());
                }
                src -= 1;
                dst -= 1;
                out[dst] = input[src];
            }
            control <<= 1;
        }
    }

    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decompresses_valid_blz_stream() {
        // len = 14 (6 payload + 8 footer), extra = 0 -> out_len = 14, stop = 0, src = 6:
        //   [0..2] = backref pair: count = 11 (8 << 12 = 0x8000), offset = 2 (field 0)
        //   [2] = b'A', [3] = b'B', [4] = b'C'
        //   [5] = control = 0b0001_0000 (0x10: lit 'C', lit 'B', lit 'A', backref count=11 offset=2)
        // Trace:
        //   out[13]='C', out[12]='B', out[11]='A' (dst=11)
        //   backref: from=11+2=13 ('C') -> out[10]='C', from=10+2=12 ('B') -> out[9]='B', ...
        //   Result: 3-byte repeating pattern "BCABCABCABCABC" ending in "ABC"!
        let mut input = Vec::new();
        input.extend_from_slice(&0x8000u16.to_le_bytes());
        input.extend_from_slice(b"ABC");
        input.push(0x10);
        input.extend_from_slice(&((8u32 << 24) | 14u32).to_le_bytes());
        input.extend_from_slice(&0u32.to_le_bytes());
        let out = decompress(&input).expect("valid BLZ stream");
        assert_eq!(out, b"BCABCABCABCABC");
    }

    #[test]
    fn rejects_excessive_output_size_and_bad_footer() {
        assert!(decompress(&[0u8; 4]).is_err());

        let mut huge = vec![0u8; 16];
        huge[8..12].copy_from_slice(&((8u32 << 24) | 16u32).to_le_bytes());
        huge[12..16].copy_from_slice(&0xFFFF_FFF0u32.to_le_bytes());
        assert!(decompress(&huge).is_err());

        let mut bad_footer = vec![0u8; 16];
        bad_footer[8..12].copy_from_slice(&((4u32 << 24) | 16u32).to_le_bytes());
        assert!(decompress(&bad_footer).is_err());

        // region_len > len
        let mut bad_region = vec![0u8; 16];
        bad_region[8..12].copy_from_slice(&((8u32 << 24) | 32u32).to_le_bytes());
        assert!(decompress(&bad_region).is_err());

        // Back-reference reading past end of output
        let mut oob_ref = Vec::new();
        oob_ref.extend_from_slice(&0x0000u16.to_le_bytes()); // count=3, offset=2 -> reads out[dst+2] at dst=len
        oob_ref.push(0x80); // immediate backref at dst == out_len
        oob_ref.extend_from_slice(&((8u32 << 24) | 11u32).to_le_bytes());
        oob_ref.extend_from_slice(&0u32.to_le_bytes());
        assert!(decompress(&oob_ref).is_err());

        // Truncated back-reference (only 1 byte left before stop)
        let mut trunc_ref = vec![0x00, 0x80];
        trunc_ref.extend_from_slice(&((8u32 << 24) | 10u32).to_le_bytes());
        trunc_ref.extend_from_slice(&0u32.to_le_bytes());
        assert!(decompress(&trunc_ref).is_err());
    }
}
