/* The colors of every bar Mica shows (the capture's, the long screenshot's, the recording's):
 * kPalLight and kPalDark (ov_base.S) hold one of each, ui_pal points at the one in use.
 * Read by assembly too, so nothing but #defines here. */
#pragma once
#define P_BG                          0    /* a bar */
#define P_EDGE                        1    /* its outline */
#define P_SEP                         2    /* a separator */
#define P_ON                          3    /* behind the tool in use */
#define P_HOVER                       4    /* behind the button under the mouse */
#define P_DOWN                        5    /* the same, pressed */
#define P_ICON                        6
#define P_ICON_ON                     7    /* the tool in use */
#define P_ICON_OFF                    8    /* nothing to undo or redo */
#define P_OK                          9    /* the check mark */
#define P_HIDE                        10   /* a color that would not show on the bar ... */
#define P_SHOWN                       11   /* ... is drawn as this in the size discs */
#define P_RING                        12   /* around the color in use */
#define P_SWATCH                      13   /* around every color */
#define P_TIP_BG                      14   /* the tooltip */
#define P_TIP_EDGE                    15
#define P_TIP_TEXT                    16
#define P_NOTE                        17   /* quiet text on a bar */
#define P_WARN                        18   /* text that asks for attention */
#define P_ACCENT                      19   /* the accent on its own */
#define P_COUNT                       20
