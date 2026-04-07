# include/

Header files used by the firmware.

## Files
- `secrets.h`: local OTAA credentials (real keys, do not publish)
- `example-secrets.h`: safe template for GitHub

## Notes
- Keep `secrets.h` private.
- If credentials are exposed, rotate keys in TTN.

See also: [`../README.md`](../README.md)
