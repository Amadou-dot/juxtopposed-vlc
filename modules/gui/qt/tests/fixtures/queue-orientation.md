# Queue orientation fixtures

These synthetic, silent two-second H.264 videos have four solid quadrants:
red and green above blue and white. Every encoded frame is 64 by 36 pixels.
Only the MP4 display matrix differs. No user media is included.

Generate the base with FFmpeg:

```sh
ffmpeg -f lavfi -i 'color=c=black:s=64x36:r=2,drawbox=x=0:y=0:w=32:h=18:color=red:t=fill,drawbox=x=32:y=0:w=32:h=18:color=lime:t=fill,drawbox=x=0:y=18:w=32:h=18:color=blue:t=fill,drawbox=x=32:y=18:w=32:h=18:color=white:t=fill' -t 2 -an -c:v libx264 -threads 1 -crf 0 -pix_fmt yuv420p /tmp/queue-orientation-base.mp4
```

Copy the video stream using the appropriate input display options:

```sh
ffmpeg <display-options> -i /tmp/queue-orientation-base.mp4 -map 0:v:0 -c copy queue-orientation-<name>.mp4
```

| Name | Display options | Visible corners: top-left, top-right, bottom-left, bottom-right |
| --- | --- | --- |
| 0 | none | red, green, blue, white |
| 90 | `-display_rotation 90` | green, white, red, blue |
| 180 | `-display_rotation 180` | white, blue, green, red |
| 270 | `-display_rotation 270` | blue, red, white, green |
| hflip | `-display_hflip` | green, red, white, blue |
| vflip | `-display_vflip` | blue, white, red, green |
| 90-hflip | `-display_rotation 90 -display_hflip` | white, green, blue, red |
| 90-vflip | `-display_rotation 90 -display_vflip` | red, blue, green, white |

The native test decodes these fixtures through VLC and checks the final aspect
ratio, size bound, and visible corner colors. Quarter-turned images must be
portrait; the encoded dimensions alone must not determine their presentation.
