function encodeDownlink(input) {
    const seconds = Number(input.data.set_interval_s);

    if (!Number.isInteger(seconds)) {
        return { errors: ["set_interval_s must be an integer"] };
    }
    if (seconds < 30 || seconds > 3600) {
        return { errors: ["set_interval_s must be between 30 and 3600"] };
    }

    return {
        fPort: 1,
        bytes: [0x01, (seconds >> 8) & 0xff, seconds & 0xff]
    };
}