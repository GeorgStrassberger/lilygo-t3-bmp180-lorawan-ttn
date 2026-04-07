function decodeUplink(input) {
    const b = input.bytes;
    if (b.length < 6) return { errors: ["payload too short"] };

    let t = (b[0] << 8) | b[1];
    let p = (b[2] << 8) | b[3];
    let a = (b[4] << 8) | b[5];

    if (t & 0x8000) t -= 0x10000;
    if (a & 0x8000) a -= 0x10000;

    return {
        data: {
            temperature_c: t / 100,
            pressure_hpa: p / 10,
            altitude_m: a / 10
        }
    };
}