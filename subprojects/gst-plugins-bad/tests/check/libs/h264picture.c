/* GStreamer
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include <gst/check/gstcheck.h>
#include <gst/codecs/gsth264picture.h>

static GstH264Picture *
new_frame (gint poc, gboolean reference)
{
  GstH264Picture *picture = gst_h264_picture_new ();

  picture->pic_order_cnt = poc;
  if (reference) {
    picture->ref = GST_H264_PICTURE_REF_SHORT_TERM;
    picture->ref_pic = TRUE;
  }

  return picture;
}

static GstH264Picture *
new_reference_frame (gint poc)
{
  return new_frame (poc, TRUE);
}

/* A stream without reordering whose VUI says max_dec_frame_buffering 1 and
 * num_reorder_frames 0, such as a game or camera stream: every stored frame
 * fills the DPB. In low-latency mode each frame must be output as soon as it
 * is stored, not when the next frame arrives. */
GST_START_TEST (test_h264_dpb_low_latency_bump_full_dpb)
{
  GstH264Dpb *dpb = gst_h264_dpb_new ();
  gint poc;

  gst_h264_dpb_set_max_num_frames (dpb, 1);
  gst_h264_dpb_set_max_num_reorder_frames (dpb, 0);

  for (poc = 0; poc <= 8; poc += 2) {
    GstH264Picture *picture = new_reference_frame (poc);
    GstH264Picture *out;

    /* Sliding window marking with num_ref_frames 1 frees the buffer */
    gst_h264_dpb_mark_all_non_ref (dpb);
    gst_h264_dpb_delete_unused (dpb);
    fail_if (gst_h264_dpb_needs_bump (dpb, picture,
            GST_H264_DPB_BUMP_LOW_LATENCY));

    gst_h264_dpb_add (dpb, picture);
    fail_if (gst_h264_dpb_has_empty_frame_buffer (dpb));

    /* C.4.5.3 still waits in normal latency mode */
    fail_if (gst_h264_dpb_needs_bump (dpb, NULL,
            GST_H264_DPB_BUMP_NORMAL_LATENCY));

    fail_unless (gst_h264_dpb_needs_bump (dpb, NULL,
            GST_H264_DPB_BUMP_LOW_LATENCY));
    out = gst_h264_dpb_bump (dpb, FALSE);
    fail_unless (out != NULL);
    fail_unless_equals_int (out->pic_order_cnt, poc);
    gst_h264_picture_unref (out);

    fail_if (gst_h264_dpb_needs_bump (dpb, NULL,
            GST_H264_DPB_BUMP_LOW_LATENCY));
  }

  gst_h264_dpb_free (dpb);
}

GST_END_TEST;

/* A stream that reorders one frame in a DPB of one frame: IDR 0, P 2, then
 * a non-reference B 1, which the decoder outputs directly because it
 * precedes P 2. P 2 must wait in the full DPB, also in very-low-latency
 * mode, or it would come before B 1. */
GST_START_TEST (test_h264_dpb_full_dpb_keeps_reorder)
{
  GstH264Dpb *dpb = gst_h264_dpb_new ();
  GstH264Picture *out;

  gst_h264_dpb_set_max_num_frames (dpb, 1);
  gst_h264_dpb_set_max_num_reorder_frames (dpb, 1);

  gst_h264_dpb_add (dpb, new_reference_frame (0));
  gst_h264_dpb_mark_all_non_ref (dpb);
  out = gst_h264_dpb_bump (dpb, FALSE);
  fail_unless (out != NULL);
  fail_unless_equals_int (out->pic_order_cnt, 0);
  gst_h264_picture_unref (out);

  gst_h264_dpb_add (dpb, new_reference_frame (2));
  fail_if (gst_h264_dpb_needs_bump (dpb, NULL,
          GST_H264_DPB_BUMP_VERY_LOW_LATENCY));

  gst_h264_dpb_free (dpb);
}

GST_END_TEST;

/* Decoding order I 0, P 8, b 1, b 5, B 2 (reference) with three frame
 * buffers and two reordered frames. Once b 1 is out, I 0 (still a
 * reference), P 8 and b 5 fill the DPB; b 5 must wait for B 2, although the
 * last output picture was a non-reference one. */
GST_START_TEST (test_h264_dpb_full_dpb_waits_after_non_reference)
{
  GstH264Dpb *dpb = gst_h264_dpb_new ();
  GstH264Picture *out;
  gint poc;

  gst_h264_dpb_set_max_num_frames (dpb, 3);
  gst_h264_dpb_set_max_num_reorder_frames (dpb, 2);

  gst_h264_dpb_add (dpb, new_frame (0, TRUE));
  gst_h264_dpb_add (dpb, new_frame (8, TRUE));
  gst_h264_dpb_add (dpb, new_frame (1, FALSE));
  for (poc = 0; poc <= 1; poc++) {
    out = gst_h264_dpb_bump (dpb, FALSE);
    fail_unless (out != NULL);
    fail_unless_equals_int (out->pic_order_cnt, poc);
    gst_h264_picture_unref (out);
  }

  gst_h264_dpb_add (dpb, new_frame (5, FALSE));
  fail_if (gst_h264_dpb_has_empty_frame_buffer (dpb));
  fail_if (gst_h264_dpb_needs_bump (dpb, NULL,
          GST_H264_DPB_BUMP_LOW_LATENCY));

  gst_h264_dpb_free (dpb);
}

GST_END_TEST;

static Suite *
h264picture_suite (void)
{
  Suite *s = suite_create ("H264 Picture");
  TCase *tc_chain = tcase_create ("dpb");

  suite_add_tcase (s, tc_chain);
  tcase_add_test (tc_chain, test_h264_dpb_low_latency_bump_full_dpb);
  tcase_add_test (tc_chain, test_h264_dpb_full_dpb_keeps_reorder);
  tcase_add_test (tc_chain, test_h264_dpb_full_dpb_waits_after_non_reference);

  return s;
}

GST_CHECK_MAIN (h264picture);
