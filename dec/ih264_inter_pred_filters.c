/******************************************************************************
 *
 * Copyright (C) 2015 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at:
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 *****************************************************************************
 * Originally developed and contributed by Ittiam Systems Pvt. Ltd, Bangalore
*/

/**
*******************************************************************************
* @file
*  ih264_inter_pred_filters.c
*
* @brief
*  Contains function definitions for inter prediction interpolation filters
*
* @author
*  ittiam
*
* @par List of Functions:
*  - ih264_inter_pred_luma_copy
*  - ih264_interleave_copy
*  - ih264_inter_pred_luma_horz
*  - ih264_inter_pred_luma_vert
*  - ih264_inter_pred_luma_horz_hpel_vert_hpel
*  - ih264_inter_pred_luma_horz_qpel
*  - ih264_inter_pred_luma_vert_qpel
*  - ih264_inter_pred_luma_horz_qpel_vert_qpel
*  - ih264_inter_pred_luma_horz_hpel_vert_qpel
*  - ih264_inter_pred_luma_horz_qpel_vert_hpel
*  - ih264_inter_pred_luma_bilinear
*  - ih264_inter_pred_chroma
*
* @remarks
*  none
*
*******************************************************************************
*/

/*****************************************************************************/
/* File Includes                                                             */
/*****************************************************************************/

/* User include files */
#include "ih264_typedefs.h"
#include "ih264_macros.h"
#include "ih264_inter_pred_filters.h"
#include "ih264_platform_macros.h"
#include "fast.h"

/* One block, four pixels at a time. X = the four new pixels at p. */
#define BLOCK4(X)                                                   \
    for(; ht > 0; ht--, pu1_src += src_strd, pu1_dst += dst_strd)   \
        for(WORD32 c = 0; c < wd; c += 4)                           \
        {                                                           \
            const UWORD8 *p = pu1_src + c;                          \
            st4(pu1_dst + c, X);                                    \
        }


/*****************************************************************************/
/* Constant Data variables                                                   */
/*****************************************************************************/
/**
 ******************************************************************************
 * @brief coefficients for 6 tap filtering
 ******************************************************************************
 */
const WORD32 ih264_g_six_tap[3] =
{
    1, -5, 20
};


/*****************************************************************************/
/*  Function definitions .                                                   */
/*****************************************************************************/

/**
*******************************************************************************
*
* @brief function for luma copy
*
* @par Description:
*  Copies the array of width 'wd' and height 'ht' from the location pointed
*  by 'src' to the location pointed by 'dst'
*
* @param[in] pu1_src
*  pointer to the source
*
* @param[out] pu1_dst
*  pointer to the destination
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  height of the array
*
* @param[in] wd
*  width of the array
*
* @param[in] pu1_tmp
*  temporary buffer
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  none
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_copy(UWORD8 *pu1_src,
                                UWORD8 *pu1_dst,
                                WORD32 src_strd,
                                WORD32 dst_strd,
                                WORD32 ht,
                                WORD32 wd,
                                UWORD8 *pu1_tmp,
                                WORD32 dydx)
{
    UNUSED(pu1_tmp);
    UNUSED(dydx);
    BLOCK4(ld4(p))
}

/**
*******************************************************************************
*
* @brief interleaved copy
*
* @par Description:
*  Copies the array of width 'wd' and height 'ht' from the location pointed
*  by 'src' to the location pointed by 'dst'
*
* @param[in] pu1_src
*  pointer to the source
*
* @param[out] pu1_dst
*  pointer to the destination
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  height of the array
*
* @param[in] wd
*  width of the array
*
* @returns
*
* @remarks
*  The alternate elements of src will be copied to alternate locations in dsr
*  Other locations are not touched
*
*******************************************************************************
*/
void ih264_interleave_copy(UWORD8 *pu1_src,
                           UWORD8 *pu1_dst,
                           WORD32 src_strd,
                           WORD32 dst_strd,
                           WORD32 ht,
                           WORD32 wd)
{
    WORD32 row, col;

    wd *= 2;
    for(row = 0; row < ht; row++)
    {
        for(col = 0; col < wd; col += 2)
        {
            pu1_dst[col] = pu1_src[col];
        }
        pu1_src += src_strd;
        pu1_dst += dst_strd;
    }
}

/**
*******************************************************************************
*
* @brief
*  Luma hpel Horizontal Interprediction
*
* @par Description:
*  Applies a 6 tap horizontal filter. The output is clipped to 8 bits.
*  Refer sec 8.4.2.2.1 titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  pointer to the source
*
* @param[out] pu1_dst
*  pointer to the destination
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  height of the array
*
* @param[in] wd
*  width of the array
*
* @param[in] pu1_tmp
*  temporary buffer
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  none
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_horz(UWORD8 *pu1_src,
                                UWORD8 *pu1_dst,
                                WORD32 src_strd,
                                WORD32 dst_strd,
                                WORD32 ht,
                                WORD32 wd,
                                UWORD8 *pu1_tmp,
                                WORD32 dydx)
{
    UNUSED(pu1_tmp);
    UNUSED(dydx);
    BLOCK4(half4(p, 1))
}

/**
*******************************************************************************
*
* @brief
*  Luma hpel Vertical Interprediction
*
* @par Description:
*  Applies a 6 tap vertical filter.The output is clipped to 8 bits
*  Refer sec 8.4.2.2.1 titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  pointer to the source
*
* @param[out] pu1_dst
*  pointer to the destination
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  height of the array
*
* @param[in] wd
*  width of the array
*
* @param[in] pu1_tmp
*  temporary buffer
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  none
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_vert(UWORD8 *pu1_src,
                                UWORD8 *pu1_dst,
                                WORD32 src_strd,
                                WORD32 dst_strd,
                                WORD32 ht,
                                WORD32 wd,
                                UWORD8 *pu1_tmp,
                                WORD32 dydx)
{
    UNUSED(pu1_tmp);
    UNUSED(dydx);
    BLOCK4(half4(p, src_strd))
}

/* Half-way in both directions: sideways first (kept in 16 bits), then down. */
FI UWORD32 centre2(const UWORD8 *t, WORD32 n)
{
    UWORD32 a = ADD2(ld4(t), ld4(t + 5 * n)), b = ADD2(ld4(t + n), ld4(t + 4 * n)),
            m = ADD2(ld4(t + 2 * n), ld4(t + 3 * n));
    WORD32 l = (WORD16)a - 5 * (WORD16)b + 20 * (WORD16)m + 512;
    WORD32 h = ((WORD32)a >> 16) - 5 * ((WORD32)b >> 16) + 20 * ((WORD32)m >> 16) + 512;
    return SAT8(l >> 10) | (SAT8(h >> 10) << 16);
}
HOT static void centre(const UWORD8 *src, UWORD8 *dst, WORD32 src_strd,
                       WORD32 dst_strd, WORD32 ht, WORD32 wd, UWORD8 *tmp)
{
    WORD32 r, c, n = 2 * wd;
    UWORD8 *t = tmp;

    src -= 2 * src_strd;
    for(r = 0; r < ht + 5; r++, src += src_strd)
        for(c = 0; c < wd; c += 4, t += 8)
        {
            const UWORD8 *p = src + c;
            UWORD32 u = ld4(p - 2), v = ld4(p - 1), w = ld4(p), x = ld4(p + 1),
                    y = ld4(p + 2), z = ld4(p + 3);
            st4(t, tap2(EV(u), EV(v), EV(w), EV(x), EV(y), EV(z), 0));
            st4(t + 4, tap2(OD(u), OD(v), OD(w), OD(x), OD(y), OD(z), 0));
        }
    for(t = tmp, r = 0; r < ht; r++, dst += dst_strd)
        for(c = 0; c < wd; c += 4, t += 8)
            st4(dst + c, centre2(t, n) | (centre2(t + 4, n) << 8));
}

/**
*******************************************************************************
*
* @brief
*  Luma Horizontal hpel & Vertical hpel Interprediction
*
* @par Description:
*  This function implements a two stage cascaded six tap filter. It
*  applies the six tap filter in the horizontal direction on the
*  predictor values, followed by applying the same filter in the
*  vertical direction on the output of the first stage. The six tap
*  filtering operation is described in sec 8.4.2.2.1 titled "Luma sample
*  interpolation process"
*
* @param[in] pu1_src
*  pointer to the source
*
* @param[out] pu1_dst
*  pointer to the destination
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  height of the array
*
* @param[in] wd
*  width of the array
*
* @param[in] pu1_tmp
*  temporary buffer
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  This function takes the 8 bit predictor values, applies the six tap
*  filter in the horizontal direction and outputs the result clipped to
*  8 bit precision. The input is stored in the buffer pointed to by
*  pu1_src while the output is stored in the buffer pointed by pu1_dst.
*  Both pu1_src and pu1_dst could point to the same buffer i.e. the
*  six tap filter could be done in place.
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_horz_hpel_vert_hpel(UWORD8 *pu1_src,
                                               UWORD8 *pu1_dst,
                                               WORD32 src_strd,
                                               WORD32 dst_strd,
                                               WORD32 ht,
                                               WORD32 wd,
                                               UWORD8 *pu1_tmp,
                                               WORD32 dydx)
{
    UNUSED(dydx);
    centre(pu1_src, pu1_dst, src_strd, dst_strd, ht, wd, pu1_tmp);
}

/**
*******************************************************************************
*
* @brief
*  Luma Horizontal qpel Interprediction
*
* @par Description:
*  This routine applies the six tap filter to the predictors in the
*  horizontal direction and interpolates them to obtain pixels at quarter
*  horizontal positions (1/4, 0) and (3/4, 0). The six tap filtering operation
*  is described in sec 8.4.2.2.1 titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  Pointer to the buffer containing the predictor values.
*
* @param[out] pu1_dst
*  Pointer to the destination buffer where the output of the six tap filter is
*  stored
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  Height of the rectangular pixel grid to be interpolated
*
* @param[in] wd
*  Width of the rectangular pixel grid to be interpolated
*
* @param[in] pu1_tmp
*  temporary buffer. UNUSED in this function
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  This function takes the 8 bit predictor values, applies the six tap
*  filter in the horizontal direction and outputs the result clipped to
*  8 bit precision. The input is stored in the buffer pointed to by
*  pu1_src while the output is stored in the buffer pointed by pu1_dst.
*  Both pu1_src and pu1_dst could point to the same buffer i.e. the
*  six tap filter could be done in place.
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_horz_qpel(UWORD8 *pu1_src,
                                     UWORD8 *pu1_dst,
                                     WORD32 src_strd,
                                     WORD32 dst_strd,
                                     WORD32 ht,
                                     WORD32 wd,
                                     UWORD8* pu1_tmp,
                                     WORD32 dydx)
{
    WORD32 o = (dydx & 3) >> 1;
    UNUSED(pu1_tmp);
    BLOCK4(avg4(half4(p, 1), ld4(p + o)))
}

/**
*******************************************************************************
*
* @brief
*  Luma vertical qpel Interprediction
*
* @par Description:
*  This routine applies the six tap filter to the predictors in the
*  vertical direction and interpolates them to obtain pixels at quarter
*  vertical positions (0, 1/4) and (0, 3/4). The six tap filtering operation
*  is described in sec 8.4.2.2.1 titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  Pointer to the buffer containing the predictor values.
*
* @param[out] pu1_dst
*  Pointer to the destination buffer where the output of the six tap filter is
*  stored
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  Height of the rectangular pixel grid to be interpolated
*
* @param[in] wd
*  Width of the rectangular pixel grid to be interpolated
*
* @param[in] pu1_tmp
*  temporary buffer. UNUSED in this function
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  This function takes the 8 bit predictor values, applies the six tap
*  filter in the horizontal direction and outputs the result clipped to
*  8 bit precision. The input is stored in the buffer pointed to by
*  pu1_src while the output is stored in the buffer pointed by pu1_dst.
*  Both pu1_src and pu1_dst could point to the same buffer i.e. the
*  six tap filter could be done in place.
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_vert_qpel(UWORD8 *pu1_src,
                                     UWORD8 *pu1_dst,
                                     WORD32 src_strd,
                                     WORD32 dst_strd,
                                     WORD32 ht,
                                     WORD32 wd,
                                     UWORD8* pu1_tmp,
                                     WORD32 dydx)
{
    WORD32 o = ((dydx >> 2) & 3) >> 1 ? src_strd : 0;
    UNUSED(pu1_tmp);
    BLOCK4(avg4(half4(p, src_strd), ld4(p + o)))
}

/**
*******************************************************************************
*
* @brief
*  Luma Horizontal qpel and vertical qpel Interprediction
*
* @par Description:
*  This routine applies the six tap filter to the predictors in the
*  vertical and horizontal direction averages them to get pixels at locations
*  (1/4, 1/4), (1/4, 3/4), (3/4, 1/4) & (3/4, 3/4). The six tap filtering operation
*  is described in sec 8.4.2.2.1 titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  Pointer to the buffer containing the predictor values.
*
* @param[out] pu1_dst
*  Pointer to the destination buffer where the output of the six tap filter is
*  stored
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  Height of the rectangular pixel grid to be interpolated
*
* @param[in] wd
*  Width of the rectangular pixel grid to be interpolated
*
* @param[in] pu1_tmp
*  temporary buffer. UNUSED in this function
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  This function takes the 8 bit predictor values, applies the six tap
*  filter in the horizontal direction and outputs the result clipped to
*  8 bit precision. The input is stored in the buffer pointed to by
*  pu1_src while the output is stored in the buffer pointed by pu1_dst.
*  Both pu1_src and pu1_dst could point to the same buffer i.e. the
*  six tap filter could be done in place.
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_horz_qpel_vert_qpel(UWORD8 *pu1_src,
                                               UWORD8 *pu1_dst,
                                               WORD32 src_strd,
                                               WORD32 dst_strd,
                                               WORD32 ht,
                                               WORD32 wd,
                                               UWORD8* pu1_tmp,
                                               WORD32 dydx)
{
    WORD32 h = ((dydx >> 2) & 3) >> 1 ? src_strd : 0, v = (dydx & 3) >> 1;
    UNUSED(pu1_tmp);
    BLOCK4(avg4(half4(p + h, 1), half4(p + v, src_strd)))
}

/**
*******************************************************************************
*
* @brief
*  Luma Horizontal qpel and vertical hpel Interprediction
*
* @par Description:
*  This routine applies the six tap filter to the predictors in the vertical
*  and horizontal direction to obtain the pixel at (1/2,1/2). It then interpolates
*  pixel at (0, 1/2) and (1/2, 1/2) to obtain pixel at (1/4, 1/2). Similarly for
*  (3/4,1/2). The six tap filtering operation is described in sec 8.4.2.2.1
*  titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  Pointer to the buffer containing the predictor values.
*
* @param[out] pu1_dst
*  Pointer to the destination buffer where the output of the six tap filter is
*  stored
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  Height of the rectangular pixel grid to be interpolated
*
* @param[in] wd
*  Width of the rectangular pixel grid to be interpolated
*
* @param[in] pu1_tmp
*  temporary buffer. UNUSED in this function
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  This function takes the 8 bit predictor values, applies the six tap
*  filter in the horizontal direction and outputs the result clipped to
*  8 bit precision. The input is stored in the buffer pointed to by
*  pu1_src while the output is stored in the buffer pointed by pu1_dst.
*  Both pu1_src and pu1_dst could point to the same buffer i.e. the
*  six tap filter could be done in place.
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_horz_qpel_vert_hpel(UWORD8 *pu1_src,
                                               UWORD8 *pu1_dst,
                                               WORD32 src_strd,
                                               WORD32 dst_strd,
                                               WORD32 ht,
                                               WORD32 wd,
                                               UWORD8* pu1_tmp,
                                               WORD32 dydx)
{
    WORD32 o = (dydx & 3) >> 1;
    centre(pu1_src, pu1_dst, src_strd, dst_strd, ht, wd, pu1_tmp);
    BLOCK4(avg4(half4(p + o, src_strd), ld4(pu1_dst + c)))
}

/*!
 **************************************************************************
 * \if Function name : ih264_inter_pred_luma_horz_hpel_vert_qpel \endif
 *
 * \brief
 *    This routine applies the six tap filter to the predictors in the horizontal
 *    and vertical direction to obtain the pixel at (1/2,1/2). It then interpolates
 *    pixel at (1/2,0) and (1/2,1/2) to obtain pixel at (1/2,1/4). Similarly for (1/2,3/4).
 *    The six tap filtering operation is described in sec 8.4.2.2.1 titled
 *    "Luma sample interpolation process"
 *
 * \param pu1_src: Pointer to the buffer containing the predictor values.
 *     pu1_src could point to the frame buffer or the predictor buffer.
 * \param pu1_dst: Pointer to the destination buffer where the output of
 *     the six tap filter followed by interpolation is stored.
 * \param wd: Width of the rectangular pixel grid to be interpolated
 * \param ht: Height of the rectangular pixel grid to be interpolated
 * \param src_strd: Width of the buffer pointed to by puc_pred.
 * \param dst_strd: Width of the destination buffer
 * \param pu1_tmp: buffer to store temporary output after 1st 6-tap filter.
 * \param dydx: x and y reference offset for qpel calculations.
 *
 * \return
 *    void
 *
 * \note
 *    This function takes the 8 bit predictor values, applies the six tap
 *    filter in the vertical direction and outputs the result clipped to
 *    8 bit precision. The input is stored in the buffer pointed to by
 *    puc_pred while the output is stored in the buffer pointed by puc_dest.
 *    Both puc_pred and puc_dest could point to the same buffer i.e. the
 *    six tap filter could be done in place.
 *
 * \para <title>
 *    <paragraph>
 *  ...
 **************************************************************************
 */
/**
*******************************************************************************
*
* @brief
*  Luma Horizontal hpel and vertical qpel Interprediction
*
* @par Description:
*  This routine applies the six tap filter to the predictors in the vertical
*  and horizontal direction to obtain the pixel at (1/2,1/2). It then interpolates
*  pixel at (1/2, 0) and (1/2, 1/2) to obtain pixel at (1/2, 1/4). Similarly for
*  (1/2, 3/4). The six tap filtering operation is described in sec 8.4.2.2.1
*  titled "Luma sample interpolation process"
*
* @param[in] pu1_src
*  Pointer to the buffer containing the predictor values.
*
* @param[out] pu1_dst
*  Pointer to the destination buffer where the output of the six tap filter is
*  stored
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] ht
*  Height of the rectangular pixel grid to be interpolated
*
* @param[in] wd
*  Width of the rectangular pixel grid to be interpolated
*
* @param[in] pu1_tmp
*  temporary buffer. UNUSED in this function
*
* @param[in] dydx
*  x and y reference offset for qpel calculations
*
* @returns
*
* @remarks
*  This function takes the 8 bit predictor values, applies the six tap
*  filter in the horizontal direction and outputs the result clipped to
*  8 bit precision. The input is stored in the buffer pointed to by
*  pu1_src while the output is stored in the buffer pointed by pu1_dst.
*  Both pu1_src and pu1_dst could point to the same buffer i.e. the
*  six tap filter could be done in place.
*
*******************************************************************************
*/
HOT void ih264_inter_pred_luma_horz_hpel_vert_qpel(UWORD8 *pu1_src,
                                               UWORD8 *pu1_dst,
                                               WORD32 src_strd,
                                               WORD32 dst_strd,
                                               WORD32 ht,
                                               WORD32 wd,
                                               UWORD8* pu1_tmp,
                                               WORD32 dydx)
{
    WORD32 o = ((dydx >> 2) & 3) >> 1 ? src_strd : 0;
    centre(pu1_src, pu1_dst, src_strd, dst_strd, ht, wd, pu1_tmp);
    BLOCK4(avg4(half4(p + o, 1), ld4(pu1_dst + c)))
}

/**
*******************************************************************************
*
* @brief This routine applies the bilinear filter to the predictors.
*
* @par Description This routine applies the bilinear filter to the predictors.
*  The  filtering operation is described in sec 8.4.2.2.1 titled
*  "Luma sample interpolation process". This function is called to obtain
*  pixels lying at the following locations (1/4,1), (3/4,1),(1,1/4), (1,3/4),
*  (1/4,1/2), (3/4,1/2), (1/2,1/4), (1/2,3/4), (3/4,1/4), (1/4,3/4), (3/4,3/4)
*  and (1/4,1/4). The function averages the two adjacent values from the two
*  input arrays in horizontal direction.
*
* @param[in] pu1_src1:
*  Pointer to the buffer containing the first input array.
*
* @param[in] pu1_src2:
*  Pointer to the buffer containing the second input array.
*
* @param[out] pu1_dst
*  pointer to the destination where the output of bilinear filter is stored.
*
* @param[in] src_strd1
*  Stride of the first input buffer
*
* @param[in] src_strd2
*  Stride of the second input buffer
*
* @param[in] dst_strd
*  destination stride of pu1_dst
*
* @param[in] ht
*  height of the array
*
* @param[in] wd
*  width of the array
*
* @returns
*
* @remarks
*  None
*
*******************************************************************************
*/
void ih264_inter_pred_luma_bilinear(UWORD8 *pu1_src1,
                                    UWORD8 *pu1_src2,
                                    UWORD8 *pu1_dst,
                                    WORD32 src_strd1,
                                    WORD32 src_strd2,
                                    WORD32 dst_strd,
                                    WORD32 ht,
                                    WORD32 wd)
{
    WORD32 row, col;
    WORD16 i2_tmp;

    for(row = 0; row < ht; row++)
    {
        for(col = 0; col < wd; col++)
        {
            i2_tmp = pu1_src1[col] + pu1_src2[col];
            i2_tmp = (i2_tmp + 1) >> 1;
            pu1_dst[col] = CLIP_U8(i2_tmp);
        }
        pu1_src1 += src_strd1;
        pu1_src2 += src_strd2;
        pu1_dst += dst_strd;
    }
}

/**
*******************************************************************************
*
* @brief Interprediction chroma filter
*
* @par Description:
*  Applies filtering to chroma samples as mentioned in sec 8.4.2.2.2 titled
*  "chroma sample interpolation process"
*
* @param[in] pu1_src
*  pointer to the source containing alternate U and V samples
*
* @param[out] pu1_dst
*  pointer to the destination
*
* @param[in] src_strd
*  source stride
*
* @param[in] dst_strd
*  destination stride
*
* @param[in] dx
*  dx value where the sample is to be produced (refer sec 8.4.2.2.2 )
*
* @param[in] dy
*  dy value where the sample is to be produced (refer sec 8.4.2.2.2 )
*
* @param[in] ht
*  integer height of the array
*
* @param[in] wd
*  integer width of the array
*
* @returns
*
* @remarks
*  None
*
*******************************************************************************
*/
HOT void ih264_inter_pred_chroma(UWORD8 *pu1_src,
                             UWORD8 *pu1_dst,
                             WORD32 src_strd,
                             WORD32 dst_strd,
                             WORD32 dx,
                             WORD32 dy,
                             WORD32 ht,
                             WORD32 wd)
{
    WORD32 c, r, ex = 8 - dx, ey = 8 - dy;

    if(!(dx | dy))
    {
        for(; ht > 0; ht--, pu1_src += src_strd, pu1_dst += dst_strd)
            for(c = 0; c < 2 * wd; c += 4)
                st4(pu1_dst + c, ld4(pu1_src + c));
        return;
    }
    /* Down one strip of four bytes at a time: the sideways sums of a row are
       used twice, as the lower and then as the upper row. */
    for(c = 0; c < 2 * wd; c += 4)
    {
        const UWORD8 *p = pu1_src + c;
        UWORD8 *q = pu1_dst + c;
        UWORD32 a = ld4(p), b = ld4(p + 2);
        UWORD32 e = EV(a) * ex + EV(b) * dx, o = OD(a) * ex + OD(b) * dx;

        for(r = 0; r < ht; r++, q += dst_strd)
        {
            UWORD32 e1, o1;
            p += src_strd;
            a = ld4(p);
            b = ld4(p + 2);
            e1 = EV(a) * ex + EV(b) * dx;
            o1 = OD(a) * ex + OD(b) * dx;
            e = (e * ey + e1 * dy + 0x00200020u) >> 6;
            o = (o * ey + o1 * dy + 0x00200020u) << 2;
            st4(q, (e & 0x00ff00ffu) | (o & 0xff00ff00u));
            e = e1;
            o = o1;
        }
    }
}
