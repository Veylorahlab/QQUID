# Artwork

`qpay-coin.png` is the Quidpay coin artwork as supplied (1254 px). The app
shows it on the first screen, the lock screen, the balance card and the
Quidpay tab, and the launch screens of both platforms use it.

`make_coin_sizes.py` makes the smaller images from it; the dark backdrop fades
to transparent around the coin:

```
python3 mobile/brand/make_coin_sizes.py mobile/brand/qpay-coin.png /tmp/coin 512 600
```

- `mobile/app/assets/qpay-coin.png` is the 512 px image.
- The launch images (`launch_coin.png` on Android, `LaunchImage*.png` on
  iPhone) are the coin on the site's background colour `#050816`, 200 points
  wide.

The app icons stay the flat logo of quidpay.org
(`website/public/assets/logo-512.png`, the same file as
`mobile/app/assets/logo.png`): the coin's fine detail does not survive at icon
sizes. Colours and type follow `website/public/style.css`; see
`mobile/app/lib/ui/theme.dart`.
