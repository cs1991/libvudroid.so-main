#include <jni.h>
#include <android/log.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>

#include "mupdf/fitz.h"
#include "mupdf/pdf.h"

#define DEBUG(args...) \
	__android_log_print(ANDROID_LOG_DEBUG, "PdfDroid", args)
#define ERROR(args...) \
	__android_log_print(ANDROID_LOG_ERROR, "PdfDroid", args)
#define INFO(args...) \
	__android_log_print(ANDROID_LOG_INFO, "PdfDroid", args)

typedef struct renderdocument_s renderdocument_t;
struct renderdocument_s {
	fz_context  *ctx;
	fz_document *doc;
};

typedef struct renderpage_s renderpage_t;
struct renderpage_s {
	fz_context      *ctx;
	fz_page         *page;
	renderdocument_t *doc_ref;
};

jint JNI_OnLoad(JavaVM *jvm, void *reserved)
{
	DEBUG("initializing PdfRender JNI library based on MuPDF 1.11");
	return JNI_VERSION_1_2;
}

#define RUNTIME_EXCEPTION "java/lang/RuntimeException"

static void throw_exception(JNIEnv *env, const char *message)
{
	jclass cls = (*env)->FindClass(env, RUNTIME_EXCEPTION);
	if (cls == NULL)
		return;
	DEBUG("Exception '%s', Message: '%s'", RUNTIME_EXCEPTION, message);
	(*env)->ThrowNew(env, cls, message);
}

JNIEXPORT jlong JNICALL
Java_org_vudroid_pdfdroid_codec_PdfDocument_open(
		JNIEnv *env, jclass clazz,
		jint fitzmemory, jstring fname, jstring pwd)
{
	renderdocument_t *doc = NULL;
	jboolean iscopy;
	const char *filename;
	const char *password;

	filename = (*env)->GetStringUTFChars(env, fname, &iscopy);
	password = (*env)->GetStringUTFChars(env, pwd,   &iscopy);

	doc = (renderdocument_t *)malloc(sizeof(renderdocument_t));
	if (!doc) {
		throw_exception(env, "Out of Memory");
		goto cleanup;
	}
	memset(doc, 0, sizeof(*doc));

	doc->ctx = fz_new_context(NULL, NULL,
			(fitzmemory > 0) ? (size_t)fitzmemory : FZ_STORE_DEFAULT);
	if (!doc->ctx) {
		throw_exception(env, "Cannot create MuPDF context");
		free(doc);
		doc = NULL;
		goto cleanup;
	}

	fz_register_document_handlers(doc->ctx);

	fz_try(doc->ctx)
	{
		doc->doc = (fz_document *)pdf_open_document(doc->ctx, filename);
	}
	fz_catch(doc->ctx)
	{
		ERROR("Cannot open document '%s': %s",
				filename, fz_caught_message(doc->ctx));
		throw_exception(env, "Cannot open PDF file");
		fz_drop_context(doc->ctx);
		free(doc);
		doc = NULL;
		goto cleanup;
	}

	if (fz_needs_password(doc->ctx, doc->doc)) {
		if (password && strlen(password) > 0) {
			int ok = fz_authenticate_password(doc->ctx, doc->doc, password);
			if (!ok) {
				throw_exception(env, "Wrong password given");
				fz_drop_document(doc->ctx, doc->doc);
				fz_drop_context(doc->ctx);
				free(doc);
				doc = NULL;
				goto cleanup;
			}
		} else {
			throw_exception(env, "PDF needs a password!");
			fz_drop_document(doc->ctx, doc->doc);
			fz_drop_context(doc->ctx);
			free(doc);
			doc = NULL;
			goto cleanup;
		}
	}

cleanup:
	(*env)->ReleaseStringUTFChars(env, fname, filename);
	(*env)->ReleaseStringUTFChars(env, pwd,   password);
	DEBUG("PdfDocument.nativeOpen(): return handle = %p", doc);
	return (jlong)(intptr_t)doc;
}

JNIEXPORT void JNICALL
Java_org_vudroid_pdfdroid_codec_PdfDocument_free(
		JNIEnv *env, jclass clazz, jlong handle)
{
	renderdocument_t *doc = (renderdocument_t *)(intptr_t)handle;
	if (doc) {
		if (doc->doc) {
			fz_drop_document(doc->ctx, doc->doc);
			doc->doc = NULL;
		}
		if (doc->ctx) {
			fz_drop_context(doc->ctx);
			doc->ctx = NULL;
		}
		/* Do NOT free(doc): pages hold doc_ref pointers and check doc->ctx.
		 * Zero the struct as a tombstone so page->doc_ref->ctx stays NULL. */
		memset(doc, 0, sizeof(*doc));
	}
}

JNIEXPORT jint JNICALL
Java_org_vudroid_pdfdroid_codec_PdfDocument_getPageCount(
		JNIEnv *env, jclass clazz, jlong handle)
{
	renderdocument_t *doc = (renderdocument_t *)(intptr_t)handle;
	int count = 0;
	fz_try(doc->ctx) {
		count = fz_count_pages(doc->ctx, doc->doc);
	}
	fz_catch(doc->ctx) {
		ERROR("getPageCount: %s", fz_caught_message(doc->ctx));
	}
	return (jint)count;
}

JNIEXPORT jlong JNICALL
Java_org_vudroid_pdfdroid_codec_PdfPage_open(
		JNIEnv *env, jclass clazz, jlong dochandle, jint pageno)
{
	renderdocument_t *doc = (renderdocument_t *)(intptr_t)dochandle;
	renderpage_t *page = NULL;

	page = (renderpage_t *)malloc(sizeof(renderpage_t));
	if (!page) {
		throw_exception(env, "Out of Memory");
		return (jlong)0;
	}
	memset(page, 0, sizeof(*page));
	page->ctx     = doc->ctx;
	page->doc_ref = doc;

	fz_try(doc->ctx) {
		page->page = fz_load_page(doc->ctx, doc->doc, pageno - 1);
	}
	fz_catch(doc->ctx) {
		ERROR("Cannot load page %d: %s", pageno, fz_caught_message(doc->ctx));
		throw_exception(env, "error loading page");
		free(page);
		page = NULL;
	}

	DEBUG("PdfPage.nativeOpenPage(): return handle = %p", page);
	return (jlong)(intptr_t)page;
}

JNIEXPORT void JNICALL
Java_org_vudroid_pdfdroid_codec_PdfPage_free(
		JNIEnv *env, jclass clazz, jlong handle)
{
	renderpage_t *page = (renderpage_t *)(intptr_t)handle;
	if (page) {
		/* Only drop page if doc is still alive (ctx != NULL) */
		if (page->page && page->doc_ref && page->doc_ref->ctx) {
			fz_try(page->doc_ref->ctx) {
				fz_drop_page(page->doc_ref->ctx, page->page);
			}
			fz_catch(page->doc_ref->ctx) {
				ERROR("PdfPage_free: fz_drop_page failed: %s",
						fz_caught_message(page->doc_ref->ctx));
			}
			page->page = NULL;
		}
		free(page);
	}
}

JNIEXPORT void JNICALL
Java_org_vudroid_pdfdroid_codec_PdfPage_getMediaBox(
		JNIEnv *env, jclass clazz, jlong handle, jfloatArray mediabox)
{
	renderpage_t *page = (renderpage_t *)(intptr_t)handle;
	fz_rect bounds;
	jfloat *bbox;

	fz_bound_page(page->ctx, page->page, &bounds);

	bbox = (*env)->GetPrimitiveArrayCritical(env, mediabox, 0);
	if (!bbox) return;
	bbox[0] = bounds.x0;
	bbox[1] = bounds.y0;
	bbox[2] = bounds.x1;
	bbox[3] = bounds.y1;
	(*env)->ReleasePrimitiveArrayCritical(env, mediabox, bbox, 0);
}

JNIEXPORT void JNICALL
Java_org_vudroid_pdfdroid_codec_PdfPage_render(
		JNIEnv *env, jclass clazz, jlong dochandle, jlong pagehandle,
		jintArray viewboxarray, jfloatArray matrixarray,
		jobject byteBuffer, jobject tempBuffer)
{
	renderdocument_t *doc  = (renderdocument_t *)(intptr_t)dochandle;
	renderpage_t     *page = (renderpage_t     *)(intptr_t)pagehandle;
	fz_context *ctx = doc->ctx;

	fz_matrix ctm;
	fz_irect  viewbox;
	jfloat         *matrix      = NULL;
	jint           *viewboxarr  = NULL;
	unsigned char  *samples     = NULL;
	unsigned short *targetBuffer = NULL;
	fz_pixmap *pixmap = NULL;
	fz_device *dev    = NULL;
	int length, val;

	matrix = (*env)->GetPrimitiveArrayCritical(env, matrixarray, 0);
	ctm.a = matrix[0]; ctm.b = matrix[1];
	ctm.c = matrix[2]; ctm.d = matrix[3];
	ctm.e = matrix[4]; ctm.f = matrix[5];
	(*env)->ReleasePrimitiveArrayCritical(env, matrixarray, matrix, 0);
	DEBUG("Matrix: %f %f %f %f %f %f",
			ctm.a, ctm.b, ctm.c, ctm.d, ctm.e, ctm.f);

	viewboxarr = (*env)->GetPrimitiveArrayCritical(env, viewboxarray, 0);
	viewbox.x0 = viewboxarr[0]; viewbox.y0 = viewboxarr[1];
	viewbox.x1 = viewboxarr[2]; viewbox.y1 = viewboxarr[3];
	(*env)->ReleasePrimitiveArrayCritical(env, viewboxarray, viewboxarr, 0);
	DEBUG("Viewbox: %d %d %d %d",
			viewbox.x0, viewbox.y0, viewbox.x1, viewbox.y1);

	samples = (unsigned char *)(*env)->GetDirectBufferAddress(env, tempBuffer);
	if (!samples) { throw_exception(env, "Cannot get temp buffer address"); return; }

	targetBuffer = (unsigned short *)(*env)->GetDirectBufferAddress(env, byteBuffer);
	if (!targetBuffer) { throw_exception(env, "Cannot get output buffer address"); return; }

	fz_try(ctx)
	{
		int w = viewbox.x1 - viewbox.x0;
		int h = viewbox.y1 - viewbox.y0;
		pixmap = fz_new_pixmap_with_bbox_and_data(
				ctx, fz_device_rgb(ctx), &viewbox, 1, samples);
		fz_clear_pixmap_with_value(ctx, pixmap, 0xff);
		dev = fz_new_draw_device(ctx, &ctm, pixmap);
		fz_run_page_contents(ctx, page->page, dev, &fz_identity, NULL);
		fz_drop_device(ctx, dev); dev = NULL;
		length = w * h;
		for (val = 0; val < length; val++) {
			unsigned int r = samples[val*4+0];
			unsigned int g = samples[val*4+1];
			unsigned int b = samples[val*4+2];
			targetBuffer[val] = (unsigned short)(
					((r & 0xF8) << 8) | ((g & 0xFC) << 3) | ((b & 0xF8) >> 3));
		}
	}
	fz_always(ctx)
	{
		if (dev)    { fz_drop_device(ctx, dev);    dev    = NULL; }
		if (pixmap) { fz_drop_pixmap(ctx, pixmap); pixmap = NULL; }
	}
	fz_catch(ctx)
	{
		ERROR("render: %s", fz_caught_message(ctx));
		throw_exception(env, "error rendering page");
	}
	DEBUG("PdfView.render() done");
}

JNIEXPORT void JNICALL
Java_org_vudroid_pdfdroid_codec_PdfPage_nativeCreateView(
		JNIEnv *env, jobject this, jlong dochandle, jlong pagehandle,
		jintArray viewboxarray, jfloatArray matrixarray,
		jintArray bufferarray)
{
	renderdocument_t *doc  = (renderdocument_t *)(intptr_t)dochandle;
	renderpage_t     *page = (renderpage_t     *)(intptr_t)pagehandle;
	fz_context *ctx = doc->ctx;
	DEBUG("PdfView(%p).nativeCreateView(%p, %p)", this, doc, page);

	fz_matrix ctm;
	fz_irect  viewbox;
	fz_pixmap *pixmap  = NULL;
	fz_device *dev     = NULL;
	jfloat *matrix     = NULL;
	jint   *viewboxarr = NULL;
	jint   *buffer     = NULL;
	int length, val;

	matrix = (*env)->GetPrimitiveArrayCritical(env, matrixarray, 0);
	ctm.a = matrix[0]; ctm.b = matrix[1];
	ctm.c = matrix[2]; ctm.d = matrix[3];
	ctm.e = matrix[4]; ctm.f = matrix[5];
	(*env)->ReleasePrimitiveArrayCritical(env, matrixarray, matrix, 0);
	DEBUG("Matrix: %f %f %f %f %f %f",
			ctm.a, ctm.b, ctm.c, ctm.d, ctm.e, ctm.f);

	viewboxarr = (*env)->GetPrimitiveArrayCritical(env, viewboxarray, 0);
	viewbox.x0 = viewboxarr[0]; viewbox.y0 = viewboxarr[1];
	viewbox.x1 = viewboxarr[2]; viewbox.y1 = viewboxarr[3];
	(*env)->ReleasePrimitiveArrayCritical(env, viewboxarray, viewboxarr, 0);
	DEBUG("Viewbox: %d %d %d %d",
			viewbox.x0, viewbox.y0, viewbox.x1, viewbox.y1);

	buffer = (*env)->GetPrimitiveArrayCritical(env, bufferarray, 0);
	if (!buffer) { throw_exception(env, "Cannot lock buffer array"); return; }

	fz_try(ctx)
	{
		int w = viewbox.x1 - viewbox.x0;
		int h = viewbox.y1 - viewbox.y0;
		/* pixbbox={0,0,w,h}. Java now sends positive ctm.d:
		 * page_y=slice.top -> output_y=0, no flip needed. */
		fz_irect pixbbox;
		pixbbox.x0 = 0; pixbbox.y0 = 0;
		pixbbox.x1 = w; pixbbox.y1 = h;
		pixmap = fz_new_pixmap_with_bbox_and_data(
				ctx, fz_device_rgb(ctx), &pixbbox, 1, (unsigned char *)buffer);
		fz_clear_pixmap_with_value(ctx, pixmap, 0xff);
		dev = fz_new_draw_device(ctx, &ctm, pixmap);
		fz_run_page_contents(ctx, page->page, dev, &fz_identity, NULL);
		fz_drop_device(ctx, dev); dev = NULL;
		/* RGBA->ARGB, no flip needed */
		length = w * h;
		{
			unsigned char *s = (unsigned char *)buffer;
			unsigned int  *d = (unsigned int  *)buffer;
			for (val = length - 1; val >= 0; val--) {
				unsigned int r = s[val*4+0], g = s[val*4+1];
				unsigned int b2= s[val*4+2], a = s[val*4+3];
				d[val] = (a << 24) | (r << 16) | (g << 8) | b2;
			}
		}	}
	fz_always(ctx)
	{
		if (dev)    { fz_drop_device(ctx, dev);    dev    = NULL; }
		if (pixmap) { fz_drop_pixmap(ctx, pixmap); pixmap = NULL; }
	}
	fz_catch(ctx)
	{
		ERROR("nativeCreateView: %s", fz_caught_message(ctx));
		(*env)->ReleasePrimitiveArrayCritical(env, bufferarray, buffer, 0);
		throw_exception(env, "error rendering page");
		return;
	}
	(*env)->ReleasePrimitiveArrayCritical(env, bufferarray, buffer, 0);
	DEBUG("PdfPage.nativeCreateView() done");
}
