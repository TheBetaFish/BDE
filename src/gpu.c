/* SPDX-License-Identifier: 0BSD */
/* Drawing with the graphics card. See gpu.h.
 *
 * Everything that's drawn for one picture is written down first, in two lists:
 * "early" copies pictures to the card, and "then" draws with them. gpu_finish
 * hands both over and waits. So the card never does anything while we're
 * changing something that it uses, and there's no need to keep track of it. */
#include <sys/stat.h>
#include <sys/types.h>

#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/sysmacros.h>
#endif

#include "gpu.h"
#include "shaders.h"
#include "vk.h"

enum { SETS = 128, KINDS = 512, CHUNK = 16 << 20, KEEP = 64 << 20 };
#ifndef CARD_PATIENCE
#define CARD_PATIENCE 10000000000u	/* nanoseconds; then it's stuck */
#endif
#define COLORS VK_FORMAT_B8G8R8A8_UNORM
#define TARGET VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
#define READ VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
#define FROM VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
#define TO VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL

#define FOR_INSTANCE(F) \
	F(DestroyInstance) F(EnumeratePhysicalDevices) \
	F(GetPhysicalDeviceProperties) F(GetPhysicalDeviceProperties2) \
	F(GetPhysicalDeviceQueueFamilyProperties) \
	F(GetPhysicalDeviceMemoryProperties) \
	F(GetPhysicalDeviceFormatProperties2) \
	F(GetPhysicalDeviceImageFormatProperties2) \
	F(EnumerateDeviceExtensionProperties) F(CreateDevice) \
	F(GetDeviceProcAddr)
#define FOR_DEVICE(F) \
	F(DestroyDevice) F(GetDeviceQueue) F(DeviceWaitIdle) \
	F(CreateCommandPool) F(DestroyCommandPool) F(ResetCommandPool) \
	F(AllocateCommandBuffers) F(BeginCommandBuffer) F(EndCommandBuffer) \
	F(CreateFence) F(DestroyFence) F(ResetFences) F(WaitForFences) \
	F(QueueSubmit) F(CreateRenderPass) F(DestroyRenderPass) \
	F(CreateFramebuffer) F(DestroyFramebuffer) F(CreateShaderModule) \
	F(DestroyShaderModule) F(CreateDescriptorSetLayout) \
	F(DestroyDescriptorSetLayout) F(CreatePipelineLayout) \
	F(DestroyPipelineLayout) F(CreateGraphicsPipelines) \
	F(DestroyPipeline) F(CreateSampler) F(DestroySampler) \
	F(CreateDescriptorPool) F(DestroyDescriptorPool) \
	F(AllocateDescriptorSets) F(FreeDescriptorSets) \
	F(UpdateDescriptorSets) F(CreateImage) F(DestroyImage) \
	F(GetImageMemoryRequirements) F(BindImageMemory) F(CreateImageView) \
	F(DestroyImageView) F(GetImageSubresourceLayout) F(CreateBuffer) \
	F(DestroyBuffer) F(GetBufferMemoryRequirements) F(BindBufferMemory) \
	F(AllocateMemory) F(FreeMemory) F(MapMemory) \
	F(InvalidateMappedMemoryRanges) F(CmdPipelineBarrier) \
	F(CmdCopyBufferToImage) F(CmdCopyImageToBuffer) F(CmdCopyImage) \
	F(CmdCopyBuffer) F(CmdBeginRenderPass) F(CmdEndRenderPass) \
	F(CmdClearAttachments) F(CmdBindPipeline) F(CmdSetViewport) \
	F(CmdSetScissor) F(CmdBindDescriptorSets) F(CmdPushConstants) \
	F(CmdDraw)
/* These are there only with an extension. */
#define FOR_SHARING(F) \
	F(GetMemoryFdKHR) F(GetMemoryFdPropertiesKHR)
#define DECLARE(name) static PFN_vk##name vk##name;
FOR_INSTANCE(DECLARE)
FOR_DEVICE(DECLARE)
FOR_SHARING(DECLARE)
static PFN_vkGetImageDrmFormatModifierPropertiesEXT
    vkGetImageDrmFormatModifierPropertiesEXT;
#undef DECLARE

enum draws { DRAW_PICTURE, DRAW_BOX, DRAW_SHADOW, DRAW_PLANET, DRAW_ROCK,
	DRAWS };

struct sets {				/* room for descriptor sets */
	VkDescriptorPool pool;
	int left;
	struct sets *next;
};

/* A picture on the card */
struct card {
	VkImage image;
	VkDeviceMemory memory;
	VkImageView view;
	VkFramebuffer frame;		/* if it can be drawn on */
	VkDescriptorSet set;
	struct sets *from;
	int w, h;
	VkImageLayout layout;
	struct region stale;		/* isn't like the surface any more */
	bool theirs, ours_now;		/* another program draws it */
	int refs;
	struct card *next;		/* in one of the lists below */
	struct card **at;
};

struct gpu_out {
	int w, h;
	VkImage image;
	VkBuffer buffer;
	VkDeviceMemory memory;
	uint32_t *px;
	bool coherent, used;
	struct gpu_out *next, **at;
};

struct gpu_planet {
	struct card *still, *spots, *map;
	VkBuffer buffer;
	VkDeviceMemory memory;
	VkDeviceSize skin_at, size;
	VkDescriptorPool pool;
	VkDescriptorSet set;
	int top;
	struct gpu_planet *next, **at;
};

/* Memory that both can use, for what goes to the card */
struct chunk {
	VkBuffer buffer;
	VkDeviceMemory memory;
	uint8_t *px;
	VkDeviceSize size, used;
	struct chunk *next;
};

static struct {
	void *lib;
	bool on, open, sharing, orders, foreign;
	char name[256];
	uint64_t device_number;
	VkInstance instance;
	VkPhysicalDevice physical;
	VkPhysicalDeviceMemoryProperties memory;
	VkDeviceSize step;		/* between things in a buffer */
	int largest;
	VkDevice device;
	uint32_t family;
	VkQueue queue;
	VkCommandPool commands;
	VkCommandBuffer early, then;
	VkFence fence;
	VkSampler sampler, exact;	/* between pixels, and one of them */
	VkRenderPass pass;
	VkDescriptorSetLayout one, many;
	VkPipelineLayout with_one, with_many;
	VkPipeline pipes[DRAWS];
	struct sets *sets;
	struct chunk *chunks;
	struct card *cards, *doomed, *target;
	struct gpu_out *outs;
	struct gpu_planet *planets, *old_planets;
	enum draws now;
	VkDescriptorSet set;
	struct kind kinds[KINDS];
	int nkinds;
} g;

static const struct painter card_painter;

/* The card did something that it can't recover from. */
static void
lost(const char *what, VkResult r)
{
	if (g.on)
		fprintf(stderr, "bryair-desktop: the graphics card can't go on "
		    "(%s: %d). The processor draws from now on.\n", what,
		    (int)r);
	g.on = false;
	/* It may just be slow. What it still uses can't be freed before. */
	if (g.device != VK_NULL_HANDLE)
		(void)vkDeviceWaitIdle(g.device);
}

bool
gpu_on(void)
{
	return g.on;
}

const char *
gpu_name(void)
{
	return g.on ? g.name : NULL;
}

uint64_t
gpu_device(void)
{
	return g.device_number;
}

void
gpu_lose(void)
{
	lost("a test", 0);
}

#define LIST_ADD(list, x) do { \
	(x)->next = (list); \
	(x)->at = &(list); \
	if ((x)->next != NULL) \
		(x)->next->at = &(x)->next; \
	(list) = (x); \
} while (0)
#define LIST_TAKE(x) do { \
	if ((x)->next != NULL) \
		(x)->next->at = (x)->at; \
	*(x)->at = (x)->next; \
	(x)->at = NULL; \
} while (0)

/* ---- Memory ---- */

static bool
memory_get(VkMemoryRequirements need, VkMemoryPropertyFlags must,
    VkMemoryPropertyFlags rather, const void *more, VkDeviceMemory *memory,
    VkMemoryPropertyFlags *got)
{
	VkMemoryAllocateInfo info = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = more,
		.allocationSize = need.size };
	uint32_t i;
	int pass;

	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < g.memory.memoryTypeCount; i++) {
			VkMemoryPropertyFlags has =
			    g.memory.memoryTypes[i].propertyFlags;
			VkMemoryPropertyFlags want = pass == 0 ? must | rather :
			    must;

			if (!(need.memoryTypeBits >> i & 1) || (has & want) !=
			    want)
				continue;
			info.memoryTypeIndex = i;
			if (vkAllocateMemory(g.device, &info, NULL, memory) !=
			    VK_SUCCESS)
				continue;
			if (got != NULL)
				*got = has;
			return true;
		}
	return false;
}

static bool
buffer_get(VkDeviceSize size, VkBufferUsageFlags use, VkMemoryPropertyFlags must,
    VkMemoryPropertyFlags rather, VkBuffer *buffer, VkDeviceMemory *memory,
    void *px, bool *coherent)
{
	VkBufferCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
		.usage = use, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
	VkMemoryRequirements need;
	VkMemoryPropertyFlags got;
	void *p = NULL;

	*buffer = VK_NULL_HANDLE;
	*memory = VK_NULL_HANDLE;
	if (vkCreateBuffer(g.device, &info, NULL, buffer) != VK_SUCCESS)
		return false;
	vkGetBufferMemoryRequirements(g.device, *buffer, &need);
	if (memory_get(need, must, rather, NULL, memory, &got) &&
	    vkBindBufferMemory(g.device, *buffer, *memory, 0) == VK_SUCCESS &&
	    (px == NULL || vkMapMemory(g.device, *memory, 0, VK_WHOLE_SIZE, 0,
	    &p) == VK_SUCCESS)) {
		if (px != NULL)
			*(void **)px = p;
		if (coherent != NULL)
			*coherent = got & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
		return true;
	}
	vkDestroyBuffer(g.device, *buffer, NULL);
	vkFreeMemory(g.device, *memory, NULL);
	*buffer = VK_NULL_HANDLE;
	*memory = VK_NULL_HANDLE;
	return false;
}

/* Room for something on its way to the card, until the picture is finished */
static uint8_t *
room_for(VkDeviceSize size, VkBuffer *buffer, VkDeviceSize *at)
{
	struct chunk *c;

	size = (size + g.step - 1) / g.step * g.step;
	for (c = g.chunks; c != NULL; c = c->next)
		if (c->size - c->used >= size)
			break;
	if (c == NULL) {
		c = calloc(1, sizeof(*c));
		if (c == NULL)
			return NULL;
		c->size = size > CHUNK ? size : CHUNK;
		if (!buffer_get(c->size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0, &c->buffer,
		    &c->memory, &c->px, NULL)) {
			free(c);
			return NULL;
		}
		c->next = g.chunks;
		g.chunks = c;
	}
	*buffer = c->buffer;
	*at = c->used;
	c->used += size;
	return c->px + *at;
}

static void
chunks_free(VkDeviceSize keep)
{
	struct chunk **p = &g.chunks, *c;

	while ((c = *p) != NULL) {
		c->used = 0;
		if (c->size <= keep) {
			keep -= c->size;
			p = &c->next;
			continue;
		}
		*p = c->next;
		vkDestroyBuffer(g.device, c->buffer, NULL);
		vkFreeMemory(g.device, c->memory, NULL);
		free(c);
	}
}

/* ---- The lists of what to do ---- */

static bool
lists_open(void)
{
	VkCommandBufferBeginInfo begin = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
	VkResult r;

	if (!g.on)
		return false;
	if (g.open)
		return true;
	r = vkResetCommandPool(g.device, g.commands, 0);
	if (r == VK_SUCCESS)
		r = vkBeginCommandBuffer(g.early, &begin);
	if (r == VK_SUCCESS)
		r = vkBeginCommandBuffer(g.then, &begin);
	if (r != VK_SUCCESS)
		lost("beginning", r);
	g.open = r == VK_SUCCESS;
	return g.open;
}

/* What was done with a picture is over before it's used in another way. */
static void
turn_into(VkCommandBuffer list, VkImage image, VkImageLayout was,
    VkImageLayout is, uint32_t from, uint32_t to)
{
	static const struct {
		VkImageLayout layout;
		VkPipelineStageFlags stage;
		VkAccessFlags access;
	} uses[] = {
		{ VK_IMAGE_LAYOUT_UNDEFINED,
		    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0 },
		{ TO, VK_PIPELINE_STAGE_TRANSFER_BIT,
		    VK_ACCESS_TRANSFER_WRITE_BIT },
		{ FROM, VK_PIPELINE_STAGE_TRANSFER_BIT,
		    VK_ACCESS_TRANSFER_READ_BIT },
		{ READ, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		    VK_ACCESS_SHADER_READ_BIT },
		{ TARGET, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
		    VK_ACCESS_COLOR_ATTACHMENT_READ_BIT },
		/* As others leave it, and get it */
		{ VK_IMAGE_LAYOUT_GENERAL,
		    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0 },
	};
	VkImageMemoryBarrier b = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.oldLayout = was, .newLayout = is, .srcQueueFamilyIndex = from,
		.dstQueueFamilyIndex = to, .image = image,
		.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
	VkPipelineStageFlags before = 0, after = 0;
	size_t i;

	for (i = 0; i < sizeof(uses) / sizeof(*uses); i++) {
		if (uses[i].layout == was) {
			before = uses[i].stage;
			b.srcAccessMask = uses[i].access;
		}
		if (uses[i].layout == is) {
			after = uses[i].stage;
			b.dstAccessMask = uses[i].access;
		}
	}
	vkCmdPipelineBarrier(list, before, after, 0, 0, NULL, 0, NULL, 1, &b);
}

static void
card_into(VkCommandBuffer list, struct card *c, VkImageLayout is)
{
	if (c->layout == is)
		return;
	turn_into(list, c->image, c->layout, is, VK_QUEUE_FAMILY_IGNORED,
	    VK_QUEUE_FAMILY_IGNORED);
	c->layout = is;
}

/* ---- Pictures ---- */

static bool
set_get(struct card *c)
{
	VkDescriptorPoolSize size = {
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SETS };
	VkDescriptorPoolCreateInfo pool = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
		.maxSets = SETS, .poolSizeCount = 1, .pPoolSizes = &size };
	VkDescriptorSetAllocateInfo info = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorSetCount = 1, .pSetLayouts = &g.one };
	VkDescriptorImageInfo image = { g.sampler, c->view, READ };
	VkWriteDescriptorSet write = {
		.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		.descriptorCount = 1, .pImageInfo = &image,
		.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER };
	struct sets *s;

	for (s = g.sets; s != NULL && s->left == 0; s = s->next)
		;
	if (s == NULL) {
		s = calloc(1, sizeof(*s));
		if (s == NULL || vkCreateDescriptorPool(g.device, &pool, NULL,
		    &s->pool) != VK_SUCCESS) {
			free(s);
			return false;
		}
		s->left = SETS;
		s->next = g.sets;
		g.sets = s;
	}
	info.descriptorPool = s->pool;
	if (vkAllocateDescriptorSets(g.device, &info, &c->set) != VK_SUCCESS)
		return false;
	s->left--;
	c->from = s;
	write.dstSet = c->set;
	vkUpdateDescriptorSets(g.device, 1, &write, 0, NULL);
	return true;
}

static void
card_end(struct card *c)
{
	if (c->set != VK_NULL_HANDLE) {
		vkFreeDescriptorSets(g.device, c->from->pool, 1, &c->set);
		c->from->left++;
	}
	vkDestroyFramebuffer(g.device, c->frame, NULL);
	vkDestroyImageView(g.device, c->view, NULL);
	vkDestroyImage(g.device, c->image, NULL);
	vkFreeMemory(g.device, c->memory, NULL);
	free(c);
}

/* Once the card doesn't need it any more */
void
gpu_forget(struct card *c)
{
	if (c == NULL || --c->refs > 0)
		return;
	/* The card stopped, and took everything along. */
	if (c->at == NULL) {
		free(c);
		return;
	}
	LIST_TAKE(c);
	if (g.open)
		LIST_ADD(g.doomed, c);
	else
		card_end(c);
}

bool
gpu_alive(const struct card *c)
{
	return g.on && c != NULL && c->at != NULL;
}

/* The view of a picture, and what else is needed to use it */
static bool
card_view(struct card *c, VkFormat format, bool solid, bool target)
{
	VkImageViewCreateInfo view = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.image = c->image, .viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = format, .components = { .a = solid ?
		    VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_IDENTITY },
		.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
	VkFramebufferCreateInfo frame = {
		.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
		.renderPass = g.pass, .attachmentCount = 1,
		.pAttachments = &c->view, .width = (uint32_t)c->w,
		.height = (uint32_t)c->h, .layers = 1 };

	return vkCreateImageView(g.device, &view, NULL, &c->view) ==
	    VK_SUCCESS && (!target || vkCreateFramebuffer(g.device, &frame,
	    NULL, &c->frame) == VK_SUCCESS) && set_get(c);
}

static struct card *
card_new(int w, int h, VkFormat format, bool target)
{
	VkImageCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.imageType = VK_IMAGE_TYPE_2D, .format = format,
		.extent = { (uint32_t)w, (uint32_t)h, 1 }, .mipLevels = 1,
		.arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = VK_IMAGE_USAGE_SAMPLED_BIT |
		    VK_IMAGE_USAGE_TRANSFER_DST_BIT | (target ?
		    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
		    VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0),
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
	VkMemoryRequirements need;
	struct card *c;

	if (!g.on || w > g.largest || h > g.largest ||
	    (c = calloc(1, sizeof(*c))) == NULL)
		return NULL;
	c->w = w;
	c->h = h;
	c->refs = 1;
	if (vkCreateImage(g.device, &info, NULL, &c->image) == VK_SUCCESS) {
		vkGetImageMemoryRequirements(g.device, c->image, &need);
		if (memory_get(need, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
		    NULL, &c->memory, NULL) && vkBindImageMemory(g.device,
		    c->image, c->memory, 0) == VK_SUCCESS && card_view(c,
		    format, false, target)) {
			LIST_ADD(g.cards, c);
			return c;
		}
	}
	card_end(c);
	/* Too big for the card, or there are too many. The processor has more
	 * room. */
	lost("no memory for a picture", 0);
	return NULL;
}

struct rows {
	uint8_t *to;
	const uint8_t *from;
	size_t w, step;
};

static void
rows_copy(void *arg, int from, int to)
{
	const struct rows *r = arg;
	int y;

	for (y = from; y < to; y++)
		memcpy(r->to + (size_t)y * r->w, r->from + (size_t)y * r->step,
		    r->w);
}

/* Copy parts of a picture from memory, with rows of so many bytes. */
static bool
card_fill(struct card *c, const void *px, size_t step, int bytes,
    const struct rect *r, int n)
{
	int i;

	if (!lists_open())
		return false;
	card_into(g.early, c, TO);
	for (i = 0; i < n; i++) {
		VkBufferImageCopy copy = {
			.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0,
			    1 },
			.imageOffset = { r[i].x, r[i].y, 0 },
			.imageExtent = { (uint32_t)r[i].w, (uint32_t)r[i].h,
			    1 } };
		struct rows rows = { .from = (const uint8_t *)px + (size_t)
		    r[i].y * step + (size_t)r[i].x * bytes, .step = step,
		    .w = (size_t)r[i].w * bytes };
		VkBuffer buffer;

		rows.to = room_for(rows.w * r[i].h, &buffer,
		    &copy.bufferOffset);
		if (rows.to == NULL) {
			lost("no memory to copy with", 0);
			return false;
		}
		rows_spread(rows_copy, &rows, 0, r[i].h, (int64_t)r[i].w *
		    r[i].h / 4);
		vkCmdCopyBufferToImage(g.early, buffer, c->image, TO, 1, &copy);
	}
	card_into(g.early, c, READ);
	return true;
}

/* The picture of a surface, as it is now */
static struct card *
card_of(struct surface *s, bool target)
{
	struct rect all = { 0, 0, s->w, s->h };
	struct card *c = s->card;

	if (!lists_open())
		return NULL;
	if (c != NULL && (c->at == NULL || (target && c->frame ==
	    VK_NULL_HANDLE))) {
		if (s->far)
			return NULL;
		gpu_forget(c);
		c = s->card = NULL;
	}
	if (c == NULL && !s->far) {
		c = s->card = card_new(s->w, s->h, COLORS, target);
		if (c == NULL)
			return NULL;
		c->stale = (struct region){ .r = { all }, .n = 1 };
	}
	if (c == NULL)
		return NULL;
	if (c->stale.n > 0 && !s->far) {
		if (!card_fill(c, s->px, (size_t)s->stride * 4, 4, c->stale.r,
		    c->stale.n))
			return NULL;
		c->stale.n = 0;
	}
	if (c->theirs && !c->ours_now) {
		turn_into(g.early, c->image, VK_IMAGE_LAYOUT_GENERAL, READ,
		    g.foreign ? VK_QUEUE_FAMILY_FOREIGN_EXT :
		    VK_QUEUE_FAMILY_EXTERNAL, g.family);
		c->ours_now = true;
	}
	return c;
}

struct surface *
gpu_seen(struct card *c)
{
	struct surface *s = calloc(1, sizeof(*s));

	if (s == NULL || c == NULL) {
		free(s);
		return NULL;
	}
	s->w = s->stride = c->w;
	s->h = c->h;
	s->clip = (struct rect){ 0, 0, s->w, s->h };
	s->far = true;
	s->card = c;
	c->refs++;
	return s;
}

struct surface *
gpu_surface(int w, int h)
{
	struct card *c = card_new(w < 1 ? 1 : w, h < 1 ? 1 : h, COLORS, true);
	struct surface *s = gpu_seen(c);

	gpu_forget(c);
	return s;
}

void
gpu_wipe(struct surface *s)
{
	/* It's cleared before something is drawn on what's undefined. */
	s->card->layout = VK_IMAGE_LAYOUT_UNDEFINED;
}

/* ---- Drawing ---- */

static void
target_end(void)
{
	if (g.target == NULL)
		return;
	vkCmdEndRenderPass(g.then);
	card_into(g.then, g.target, READ);
	g.target = NULL;
}

/* From now on, draw on this. */
static bool
target_set(struct surface *s)
{
	struct card *c = card_of(s, true);
	VkRenderPassBeginInfo begin = {
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderPass = g.pass };
	VkViewport view = { 0, 0, s->w, s->h, 0, 1 };
	VkRect2D all = { { 0, 0 }, { (uint32_t)s->w, (uint32_t)s->h } };
	bool fresh;

	if (c == NULL || c->frame == VK_NULL_HANDLE)
		return false;
	if (g.target == c)
		return true;
	target_end();
	fresh = c->layout == VK_IMAGE_LAYOUT_UNDEFINED;
	card_into(g.then, c, TARGET);
	begin.framebuffer = c->frame;
	begin.renderArea = all;
	vkCmdBeginRenderPass(g.then, &begin, VK_SUBPASS_CONTENTS_INLINE);
	vkCmdSetViewport(g.then, 0, 1, &view);
	vkCmdSetScissor(g.then, 0, 1, &all);
	if (fresh) {
		VkClearAttachment none = { VK_IMAGE_ASPECT_COLOR_BIT, 0,
		    { .color = { .float32 = { 0 } } } };
		VkClearRect rect = { all, 0, 1 };

		vkCmdClearAttachments(g.then, 1, &none, 1, &rect);
	}
	g.target = c;
	g.now = DRAWS;
	g.set = VK_NULL_HANDLE;
	return true;
}

/* Everything that's drawn is a rectangle, with a few numbers for the shader. */
static void
draw(enum draws what, VkDescriptorSet set, struct rect c, float *push,
    size_t size)
{
	VkPipelineLayout layout = what >= DRAW_PLANET ? g.with_many :
	    g.with_one;

	if (rect_empty(c))
		return;
	push[0] = 2.0f * c.x / g.target->w - 1;
	push[1] = 2.0f * c.y / g.target->h - 1;
	push[2] = 2.0f * (c.x + c.w) / g.target->w - 1;
	push[3] = 2.0f * (c.y + c.h) / g.target->h - 1;
	if (g.now != what)
		vkCmdBindPipeline(g.then, VK_PIPELINE_BIND_POINT_GRAPHICS,
		    g.pipes[what]);
	if (set != VK_NULL_HANDLE && g.set != set) {
		vkCmdBindDescriptorSets(g.then, VK_PIPELINE_BIND_POINT_GRAPHICS,
		    layout, 0, 1, &set, 0, NULL);
		g.set = set;
	}
	g.now = what;
	vkCmdPushConstants(g.then, layout, VK_SHADER_STAGE_VERTEX_BIT |
	    VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)size, push);
	vkCmdDraw(g.then, 4, 1, 0, 0);
}

static void
rect_put(float *to, struct rect r)
{
	to[0] = r.x;
	to[1] = r.y;
	to[2] = r.w;
	to[3] = r.h;
}

static void
color_put(float *to, uint32_t c)
{
	to[0] = (c >> 16 & 255) / 255.0f;
	to[1] = (c >> 8 & 255) / 255.0f;
	to[2] = (c & 255) / 255.0f;
	to[3] = (c >> 24) / 255.0f;
}

enum { AS_IT_IS = 1, OPAQUE = 2, MASKED = 4 };
struct picture_push {
	float box[4], at[4], mask[4], radii[2], alpha;
	uint32_t how;
};

static void
picture(struct surface *to, struct surface *from, struct rect at, struct rect c,
    int alpha, uint32_t how, struct picture_push *p)
{
	struct card *f;

	c = rect_and(c, at);
	if (rect_empty(c))
		return;
	/* The other one first: it may have to be drawn before. */
	f = card_of(from, false);
	if (f == NULL || f->layout == VK_IMAGE_LAYOUT_UNDEFINED ||
	    !target_set(to) || f == g.target)
		return;
	if (at.w == from->w && at.h == from->h)
		how |= AS_IT_IS;
	rect_put(p->at, at);
	p->alpha = alpha / 256.0f;
	p->how = how;
	draw(DRAW_PICTURE, f->set, c, p->box, sizeof(*p));
}

static void
card_picture(struct surface *to, struct surface *from, struct rect at,
    struct rect clip, int alpha, bool opaque)
{
	struct picture_push p = { 0 };

	picture(to, from, at, clip, alpha, opaque ? OPAQUE : 0, &p);
}

void
gpu_masked(struct surface *to, struct surface *from, struct rect at,
    struct rect mask, float top_radius, float bottom_radius)
{
	struct picture_push p = { .radii = { top_radius, bottom_radius } };

	rect_put(p.mask, mask);
	picture(to, from, at, rect_and(to->clip, mask), 256, MASKED, &p);
}

static void
card_round(struct surface *to, struct rect r, float tr, float br, float width,
    uint32_t top, uint32_t bottom)
{
	struct {
		float box[4], at[4], top[4], bottom[4], radii[2], line;
	} p = { .radii = { tr, br }, .line = width };

	if (!target_set(to))
		return;
	rect_put(p.at, r);
	color_put(p.top, top);
	color_put(p.bottom, bottom);
	draw(DRAW_BOX, VK_NULL_HANDLE, rect_and(r, to->clip), p.box, sizeof(p));
}

static void
card_shadow(struct surface *to, struct rect r, float blur, uint32_t color,
    struct rect all, struct rect hole)
{
	struct {
		float box[4], at[4], tint[4], blur;
	} p = { .blur = blur };
	struct rect c = rect_and(all, to->clip), h = rect_and(hole, c);
	int below = h.y + h.h, right = h.x + h.w;

	if (rect_empty(c) || !target_set(to))
		return;
	rect_put(p.at, r);
	color_put(p.tint, color);
	if (rect_empty(h)) {
		draw(DRAW_SHADOW, VK_NULL_HANDLE, c, p.box, sizeof(p));
		return;
	}
	draw(DRAW_SHADOW, VK_NULL_HANDLE, (struct rect){ c.x, c.y, c.w, h.y -
	    c.y }, p.box, sizeof(p));
	draw(DRAW_SHADOW, VK_NULL_HANDLE, (struct rect){ c.x, below, c.w, c.y +
	    c.h - below }, p.box, sizeof(p));
	draw(DRAW_SHADOW, VK_NULL_HANDLE, (struct rect){ c.x, h.y, h.x - c.x,
	    h.h }, p.box, sizeof(p));
	draw(DRAW_SHADOW, VK_NULL_HANDLE, (struct rect){ right, h.y, c.x + c.w -
	    right, h.h }, p.box, sizeof(p));
}

static void
card_touched(struct surface *s, struct rect r)
{
	region_add(&s->card->stale, rect_and(r, (struct rect){ 0, 0, s->w,
	    s->h }));
}

static const struct painter card_painter = { .picture = card_picture,
	.round = card_round, .shadow = card_shadow, .touched = card_touched,
	.forget = gpu_forget };

/* ---- The planet ---- */

struct gpu_planet *
gpu_planet_new(struct surface *still, const struct gpu_spot *spots, int top,
    const uint32_t *map, int tw, int th, const struct gpu_shapes *shapes)
{
	struct rect all = { 0, 0, still->w, still->h - top };
	struct rect whole = { 0, 0, tw, th };
	VkDescriptorPoolSize sizes[] = {
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
	VkDescriptorPoolCreateInfo pool = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.maxSets = 1, .poolSizeCount = 2, .pPoolSizes = sizes };
	VkDescriptorSetAllocateInfo info = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorSetCount = 1, .pSetLayouts = &g.many };
	VkDescriptorImageInfo images[3];
	VkDescriptorBufferInfo buffers[2];
	VkWriteDescriptorSet writes[5];
	VkBufferCopy copies[2] = { 0 };
	VkMemoryBarrier done = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_SHADER_READ_BIT };
	struct gpu_planet *p;
	VkBuffer from[2];
	uint8_t *to[2];
	size_t bytes = (size_t)shapes->n * 4;
	int i;

	if (!lists_open() || (p = calloc(1, sizeof(*p))) == NULL)
		return NULL;
	LIST_ADD(g.planets, p);
	p->top = top;
	/* Without a planet on the screen, there still has to be something. */
	if (all.h < 1)
		all.h = 1;
	p->still = card_of(still, false);
	if (p->still != NULL)
		p->still->refs++;
	p->spots = card_new(all.w, all.h, VK_FORMAT_R16G16B16A16_UINT, false);
	p->map = card_new(tw, th, COLORS, false);
	/* Each begins where the card can find it. */
	p->skin_at = (bytes + g.step - 1) / g.step * g.step;
	p->size = p->skin_at + bytes * 4;
	if (p->still == NULL || p->spots == NULL || p->map == NULL ||
	    !card_fill(p->spots, spots, (size_t)all.w * sizeof(*spots),
	    sizeof(*spots), &all, 1) || !card_fill(p->map, map, (size_t)tw * 4,
	    4, &whole, 1) || !buffer_get(p->size,
	    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
	    VK_BUFFER_USAGE_TRANSFER_DST_BIT, 0,
	    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &p->buffer, &p->memory, NULL,
	    NULL) || vkCreateDescriptorPool(g.device, &pool, NULL, &p->pool) !=
	    VK_SUCCESS)
		goto failed;
	info.descriptorPool = p->pool;
	to[0] = room_for(bytes, &from[0], &copies[0].srcOffset);
	to[1] = room_for(bytes * 4, &from[1], &copies[1].srcOffset);
	if (to[0] == NULL || to[1] == NULL || vkAllocateDescriptorSets(g.device,
	    &info, &p->set) != VK_SUCCESS)
		goto failed;
	memcpy(to[0], shapes->high, bytes);
	memcpy(to[1], shapes->skin, bytes * 4);
	copies[1].dstOffset = p->skin_at;
	for (i = 0; i < 2; i++) {
		copies[i].size = bytes * (i == 0 ? 1 : 4);
		vkCmdCopyBuffer(g.early, from[i], p->buffer, 1, &copies[i]);
		buffers[i] = (VkDescriptorBufferInfo){ p->buffer,
		    copies[i].dstOffset, copies[i].size };
	}
	vkCmdPipelineBarrier(g.early, VK_PIPELINE_STAGE_TRANSFER_BIT,
	    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &done, 0, NULL, 0,
	    NULL);
	images[0] = (VkDescriptorImageInfo){ g.exact, p->still->view, READ };
	images[1] = (VkDescriptorImageInfo){ g.exact, p->spots->view, READ };
	images[2] = (VkDescriptorImageInfo){ g.exact, p->map->view, READ };
	for (i = 0; i < 5; i++)
		writes[i] = (VkWriteDescriptorSet){
		    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		    .dstSet = p->set, .dstBinding = (uint32_t)i,
		    .descriptorCount = 1, .descriptorType = i < 3 ?
		    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER :
		    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pImageInfo = i < 3 ?
		    &images[i] : NULL, .pBufferInfo = i < 3 ? NULL :
		    &buffers[i - 3] };
	vkUpdateDescriptorSets(g.device, 5, writes, 0, NULL);
	return p;
failed:
	gpu_planet_free(p);
	return NULL;
}

static void
planet_end(struct gpu_planet *p)
{
	vkDestroyDescriptorPool(g.device, p->pool, NULL);
	vkDestroyBuffer(g.device, p->buffer, NULL);
	vkFreeMemory(g.device, p->memory, NULL);
	free(p);
}

void
gpu_planet_free(struct gpu_planet *p)
{
	if (p == NULL)
		return;
	gpu_forget(p->still);
	gpu_forget(p->spots);
	gpu_forget(p->map);
	if (p->at == NULL) {
		free(p);
		return;
	}
	LIST_TAKE(p);
	if (g.open)
		LIST_ADD(g.old_planets, p);
	else
		planet_end(p);
}

void
gpu_planet_draw(struct gpu_planet *p, struct surface *to, struct rect r,
    uint32_t turn, int shift)
{
	struct {
		float box[4];
		uint32_t turn, shift;
		int32_t top;
	} push = { .turn = turn, .shift = (uint32_t)shift, .top = p->top };

	if (target_set(to))
		draw(DRAW_PLANET, p->set, rect_and(r, to->clip), push.box,
		    sizeof(push));
}

void
gpu_rock_draw(struct gpu_planet *p, struct surface *to, struct rect r,
    const struct gpu_rock *rock)
{
	struct {
		float box[4];
		struct gpu_rock rock;
	} push = { .rock = *rock };

	if (target_set(to))
		draw(DRAW_ROCK, p->set, rect_and(r, to->clip), push.box,
		    sizeof(push));
}

/* ---- What comes out ---- */

static void
out_end(struct gpu_out *o)
{
	vkDestroyImage(g.device, o->image, NULL);
	vkDestroyBuffer(g.device, o->buffer, NULL);
	vkFreeMemory(g.device, o->memory, NULL);
	o->px = NULL;
}

/* Nothing is written down between two pictures, so it isn't used. */
void
gpu_out_free(struct gpu_out *o)
{
	if (o == NULL)
		return;
	if (o->at != NULL) {
		LIST_TAKE(o);
		out_end(o);
	}
	free(o);
}

uint32_t *
gpu_out_px(struct gpu_out *o)
{
	return o->px;
}

struct gpu_out *
gpu_out_new(int w, int h)
{
	struct gpu_out *o = g.on ? calloc(1, sizeof(*o)) : NULL;

	if (o == NULL)
		return NULL;
	o->w = w;
	o->h = h;
	if (!buffer_get((VkDeviceSize)w * h * 4,
	    VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
	    VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &o->buffer, &o->memory, &o->px,
	    &o->coherent)) {
		free(o);
		return NULL;
	}
	LIST_ADD(g.outs, o);
	return o;
}

/* Can pictures with this order of pixels be used so, and shared? */
static bool
order_works(VkFormat format, uint64_t order, VkImageUsageFlags use,
    VkExternalMemoryFeatureFlags must)
{
	VkPhysicalDeviceImageDrmFormatModifierInfoEXT with = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
		.drmFormatModifier = order,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE };
	VkPhysicalDeviceExternalImageFormatInfo outside = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
		.pNext = g.orders ? &with : NULL,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
	VkPhysicalDeviceImageFormatInfo2 info = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
		.pNext = &outside, .format = format,
		.type = VK_IMAGE_TYPE_2D, .tiling = g.orders ?
		    VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT :
		    VK_IMAGE_TILING_LINEAR, .usage = use };
	VkExternalImageFormatProperties external = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES };
	VkImageFormatProperties2 found = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
		.pNext = &external };

	return vkGetPhysicalDeviceImageFormatProperties2(g.physical, &info,
	    &found) == VK_SUCCESS &&
	    (external.externalMemoryProperties.externalMemoryFeatures & must) ==
	    must;
}

/* The orders of pixels that the card knows for a format, with what's needed */
static int
orders_get(VkFormat format, VkFormatFeatureFlags need, uint64_t *orders,
    int *planes, int most)
{
	VkDrmFormatModifierPropertiesListEXT list = {
		.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT };
	VkFormatProperties2 found = {
		.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,
		.pNext = g.orders ? &list : NULL };
	VkDrmFormatModifierPropertiesEXT *all;
	uint32_t i;
	int n = 0;

	vkGetPhysicalDeviceFormatProperties2(g.physical, format, &found);
	if (!g.orders) {
		/* Rows one after the other are all that can be told. */
		if ((found.formatProperties.linearTilingFeatures & need) !=
		    need)
			return 0;
		orders[0] = 0;
		planes[0] = 1;
		return 1;
	}
	all = calloc(list.drmFormatModifierCount + 1, sizeof(*all));
	if (all == NULL)
		return 0;
	list.pDrmFormatModifierProperties = all;
	vkGetPhysicalDeviceFormatProperties2(g.physical, format, &found);
	for (i = 0; i < list.drmFormatModifierCount && n < most; i++)
		if ((all[i].drmFormatModifierTilingFeatures & need) == need &&
		    all[i].drmFormatModifierPlaneCount <= SHARE_PLANES) {
			orders[n] = all[i].drmFormatModifier;
			planes[n++] = (int)all[i].drmFormatModifierPlaneCount;
		}
	free(all);
	return n;
}

struct gpu_out *
gpu_out_share(int w, int h, const struct kind *kinds, int n,
    struct share *share)
{
	uint64_t mine[128], both[128];
	int planes[128], i, k, count, nboth = 0;
	VkImageDrmFormatModifierListCreateInfoEXT list = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
		.pDrmFormatModifiers = both };
	VkExternalMemoryImageCreateInfo outside = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
		.pNext = g.orders ? &list : NULL,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
	VkImageCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.pNext = &outside, .imageType = VK_IMAGE_TYPE_2D,
		.format = COLORS, .extent = { (uint32_t)w, (uint32_t)h, 1 },
		.mipLevels = 1, .arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT, .tiling = g.orders ?
		    VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT :
		    VK_IMAGE_TILING_LINEAR,
		.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
	VkMemoryDedicatedAllocateInfo alone = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
	VkExportMemoryAllocateInfo export = {
		.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
		.pNext = &alone,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
	VkImageDrmFormatModifierPropertiesEXT order = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT };
	VkMemoryGetFdInfoKHR get = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
	VkMemoryRequirements need;
	struct gpu_out *o;
	int fd = -1;

	if (!g.on || !g.sharing || w > g.largest || h > g.largest)
		return NULL;
	/* What both of us know */
	count = orders_get(COLORS, VK_FORMAT_FEATURE_TRANSFER_DST_BIT, mine,
	    planes, 128);
	for (i = 0; i < count; i++)
		for (k = 0; k < n; k++)
			if (kinds[k].format == KIND_XRGB && kinds[k].order ==
			    mine[i] && order_works(COLORS, mine[i], info.usage,
			    VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)) {
				both[nboth] = mine[i];
				planes[nboth++] = planes[i];
				break;
			}
	if (nboth == 0 || (o = calloc(1, sizeof(*o))) == NULL)
		return NULL;
	list.drmFormatModifierCount = (uint32_t)nboth;
	o->w = w;
	o->h = h;
	LIST_ADD(g.outs, o);
	*share = (struct share){ .w = w, .h = h, .format = KIND_XRGB, .n = 1,
	    .fd = { -1, -1, -1, -1 } };
	if (vkCreateImage(g.device, &info, NULL, &o->image) != VK_SUCCESS)
		goto failed;
	vkGetImageMemoryRequirements(g.device, o->image, &need);
	alone.image = o->image;
	if (!memory_get(need, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &export,
	    &o->memory, NULL) || vkBindImageMemory(g.device, o->image,
	    o->memory, 0) != VK_SUCCESS)
		goto failed;
	if (g.orders) {
		if (vkGetImageDrmFormatModifierPropertiesEXT(g.device, o->image,
		    &order) != VK_SUCCESS)
			goto failed;
		share->order = order.drmFormatModifier;
		for (i = 0; i < nboth; i++)
			if (both[i] == share->order)
				share->n = planes[i];
	}
	get.memory = o->memory;
	if (vkGetMemoryFdKHR(g.device, &get, &fd) != VK_SUCCESS)
		goto failed;
	for (i = 0; i < share->n; i++) {
		VkImageSubresource part = { g.orders ? (VkImageAspectFlags)
		    VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT << i :
		    (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
		VkSubresourceLayout where;

		vkGetImageSubresourceLayout(g.device, o->image, &part, &where);
		share->offset[i] = (uint32_t)where.offset;
		share->stride[i] = (uint32_t)where.rowPitch;
		share->fd[i] = i == 0 ? fd : dup(fd);
	}
	return o;
failed:
	gpu_out_free(o);
	return NULL;
}

/* ---- Pictures of other programs ---- */

int
gpu_kinds(const struct kind **kinds)
{
	*kinds = g.kinds;
	return g.on ? g.nkinds : 0;
}

static VkFormat
format_of(uint32_t kind)
{
	return kind == KIND_XRGB || kind == KIND_ARGB ? COLORS :
	    kind == KIND_XBGR || kind == KIND_ABGR ? VK_FORMAT_R8G8B8A8_UNORM :
	    VK_FORMAT_UNDEFINED;
}

static void
kinds_find(void)
{
	static const uint32_t formats[] = { KIND_ARGB, KIND_XRGB, KIND_ABGR,
		KIND_XBGR };
	uint64_t orders[128];
	int planes[128], i, k, n;

	g.nkinds = 0;
	for (i = 0; i < 4 && g.sharing; i++) {
		n = orders_get(format_of(formats[i]),
		    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
		    VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT, orders,
		    planes, 128);
		for (k = 0; k < n && g.nkinds < KINDS; k++)
			if (order_works(format_of(formats[i]), orders[k],
			    VK_IMAGE_USAGE_SAMPLED_BIT,
			    VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT))
				g.kinds[g.nkinds++] = (struct kind){
				    formats[i], 0, orders[k] };
	}
}

struct card *
gpu_import(const struct share *share)
{
	VkSubresourceLayout planes[SHARE_PLANES] = { 0 };
	VkImageDrmFormatModifierExplicitCreateInfoEXT order = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
		.drmFormatModifier = share->order,
		.drmFormatModifierPlaneCount = (uint32_t)share->n,
		.pPlaneLayouts = planes };
	VkExternalMemoryImageCreateInfo outside = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
		.pNext = g.orders ? &order : NULL,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
	VkImageCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.pNext = &outside, .imageType = VK_IMAGE_TYPE_2D,
		.format = format_of(share->format), .extent = {
		    (uint32_t)share->w, (uint32_t)share->h, 1 },
		.mipLevels = 1, .arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT, .tiling = g.orders ?
		    VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT :
		    VK_IMAGE_TILING_LINEAR,
		.usage = VK_IMAGE_USAGE_SAMPLED_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
	VkMemoryFdPropertiesKHR fits = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
	VkMemoryDedicatedAllocateInfo alone = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
	VkImportMemoryFdInfoKHR import = {
		.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
		.pNext = &alone,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
	VkImageSubresource part = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
	VkSubresourceLayout where;
	VkMemoryRequirements need;
	struct stat first, other;
	struct card *c;
	off_t size;
	int i;

	for (i = 0; i < g.nkinds; i++)
		if (g.kinds[i].format == share->format && g.kinds[i].order ==
		    share->order)
			break;
	if (!g.on || i == g.nkinds || share->w > g.largest || share->h >
	    g.largest || share->n < 1 || share->n > SHARE_PLANES ||
	    fstat(share->fd[0], &first) < 0)
		return NULL;
	/* All of it has to be in one piece of memory. */
	for (i = 0; i < share->n; i++) {
		if (fstat(share->fd[i], &other) < 0 || other.st_ino !=
		    first.st_ino || other.st_dev != first.st_dev)
			return NULL;
		planes[i].offset = share->offset[i];
		planes[i].rowPitch = share->stride[i];
	}
	/* The driver believes what it's told, so check what can be checked. */
	size = lseek(share->fd[0], 0, SEEK_END);
	if (share->order == 0 && (share->n != 1 || share->stride[0] <
	    (uint32_t)share->w * 4 || share->offset[0] + (int64_t)
	    share->stride[0] * (share->h - 1) + share->w * 4 > size))
		return NULL;
	if (vkGetMemoryFdPropertiesKHR(g.device, import.handleType,
	    share->fd[0], &fits) != VK_SUCCESS || (c = calloc(1, sizeof(*c))) ==
	    NULL)
		return NULL;
	c->w = share->w;
	c->h = share->h;
	c->refs = 1;
	c->theirs = true;
	/* It's in order when it comes, so this is only what we take it for. */
	c->layout = READ;
	if (vkCreateImage(g.device, &info, NULL, &c->image) != VK_SUCCESS)
		goto failed;
	if (!g.orders) {
		vkGetImageSubresourceLayout(g.device, c->image, &part, &where);
		if (where.rowPitch != share->stride[0])
			goto failed;
	}
	vkGetImageMemoryRequirements(g.device, c->image, &need);
	need.memoryTypeBits &= fits.memoryTypeBits;
	if (size < 0 || (VkDeviceSize)size < need.size)
		goto failed;
	alone.image = c->image;
	import.fd = dup(share->fd[0]);		/* the driver closes it */
	if (import.fd < 0)
		goto failed;
	if (!memory_get(need, 0, 0, &import, &c->memory, NULL)) {
		close(import.fd);
		goto failed;
	}
	if (vkBindImageMemory(g.device, c->image, c->memory, g.orders ? 0 :
	    share->offset[0]) != VK_SUCCESS || !card_view(c, info.format,
	    share->format == KIND_XRGB || share->format == KIND_XBGR, false))
		goto failed;
	LIST_ADD(g.cards, c);
	return c;
failed:
	card_end(c);
	return NULL;
}

/* ---- Getting it done ---- */

static void
out_copy(struct card *c, struct gpu_out *o, const struct rect *r, int n)
{
	uint32_t others = g.foreign ? VK_QUEUE_FAMILY_FOREIGN_EXT :
	    VK_QUEUE_FAMILY_EXTERNAL;
	VkMemoryBarrier seen = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_HOST_READ_BIT };
	VkImageSubresourceLayers all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	int i;

	card_into(g.then, c, FROM);
	if (o->image != VK_NULL_HANDLE)
		turn_into(g.then, o->image, o->used ? VK_IMAGE_LAYOUT_GENERAL :
		    VK_IMAGE_LAYOUT_UNDEFINED, TO, o->used ? others :
		    VK_QUEUE_FAMILY_IGNORED, o->used ? g.family :
		    VK_QUEUE_FAMILY_IGNORED);
	for (i = 0; i < n; i++) {
		struct rect a = rect_and(r[i], (struct rect){ 0, 0, c->w <
		    o->w ? c->w : o->w, c->h < o->h ? c->h : o->h });
		VkOffset3D at = { a.x, a.y, 0 };
		VkExtent3D size = { (uint32_t)a.w, (uint32_t)a.h, 1 };

		if (rect_empty(a))
			continue;
		if (o->image != VK_NULL_HANDLE) {
			VkImageCopy copy = { all, at, all, at, size };

			vkCmdCopyImage(g.then, c->image, FROM, o->image, TO, 1,
			    &copy);
		} else {
			VkBufferImageCopy copy = {
				((VkDeviceSize)a.y * o->w + a.x) * 4,
				(uint32_t)o->w, 0, all, at, size };

			vkCmdCopyImageToBuffer(g.then, c->image, FROM,
			    o->buffer, 1, &copy);
		}
	}
	if (o->image != VK_NULL_HANDLE) {
		turn_into(g.then, o->image, TO, VK_IMAGE_LAYOUT_GENERAL,
		    g.family, others);
		o->used = true;
	} else
		vkCmdPipelineBarrier(g.then, VK_PIPELINE_STAGE_TRANSFER_BIT,
		    VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &seen, 0, NULL, 0, NULL);
	card_into(g.then, c, READ);
}

/* What was forgotten can go now. */
static void
clean_up(void)
{
	struct gpu_planet *p;
	struct card *c;

	while ((p = g.old_planets) != NULL) {
		LIST_TAKE(p);
		planet_end(p);
	}
	while ((c = g.doomed) != NULL) {
		LIST_TAKE(c);
		card_end(c);
	}
	chunks_free(KEEP);
}

bool
gpu_finish(struct surface *s, struct gpu_out *o, const struct rect *r, int n)
{
	VkCommandBuffer lists[2] = { g.early, g.then };
	VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		.commandBufferCount = 2, .pCommandBuffers = lists };
	VkMappedMemoryRange range = {
		.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
		.size = VK_WHOLE_SIZE };
	struct card *c = o != NULL ? card_of(s, true) : NULL;
	VkResult res;

	if (!g.open)
		return g.on;
	target_end();
	if (c != NULL && c->layout != VK_IMAGE_LAYOUT_UNDEFINED)
		out_copy(c, o, r, n);
	for (c = g.cards; c != NULL; c = c->next)
		if (c->ours_now) {
			turn_into(g.then, c->image, READ,
			    VK_IMAGE_LAYOUT_GENERAL, g.family, g.foreign ?
			    VK_QUEUE_FAMILY_FOREIGN_EXT :
			    VK_QUEUE_FAMILY_EXTERNAL);
			c->ours_now = false;
		}
	g.open = false;
	res = vkEndCommandBuffer(g.early);
	if (res == VK_SUCCESS)
		res = vkEndCommandBuffer(g.then);
	if (res == VK_SUCCESS)
		res = vkResetFences(g.device, 1, &g.fence);
	if (res == VK_SUCCESS)
		res = vkQueueSubmit(g.queue, 1, &submit, g.fence);
	if (res == VK_SUCCESS)
		res = vkWaitForFences(g.device, 1, &g.fence, VK_TRUE,
		    CARD_PATIENCE);
	if (res != VK_SUCCESS) {
		lost("drawing", res);
		return false;
	}
	if (o != NULL && o->px != NULL && !o->coherent) {
		range.memory = o->memory;
		vkInvalidateMappedMemoryRanges(g.device, 1, &range);
	}
	clean_up();
	return true;
}

/* ---- Beginning and end ---- */

static bool
has(const VkExtensionProperties *all, uint32_t n, const char *name)
{
	uint32_t i;

	for (i = 0; i < n; i++)
		if (strcmp(all[i].extensionName, name) == 0)
			return true;
	return false;
}

static VkExtensionProperties *
extensions_of(VkPhysicalDevice d, uint32_t *n)
{
	VkExtensionProperties *all;

	*n = 0;
	if (vkEnumerateDeviceExtensionProperties(d, NULL, n, NULL) !=
	    VK_SUCCESS)
		return NULL;
	all = calloc(*n + 1, sizeof(*all));
	if (all == NULL || vkEnumerateDeviceExtensionProperties(d, NULL, n,
	    all) < 0)
		*n = 0;
	return all;
}

/* The part of it that draws, or -1 */
static int
family_of(VkPhysicalDevice d)
{
	VkQueueFamilyProperties all[16];
	uint32_t n = 16, i;

	vkGetPhysicalDeviceQueueFamilyProperties(d, &n, all);
	for (i = 0; i < n; i++)
		if (all[i].queueCount > 0 && (all[i].queueFlags &
		    VK_QUEUE_GRAPHICS_BIT))
			return (int)i;
	return -1;
}

/* Its number as a file in /dev, which other programs know it by. The other one,
 * which it has for its screens, is used to look for it, too. */
static uint64_t
number_of(VkPhysicalDevice d, bool known, uint64_t *other)
{
	VkPhysicalDeviceDrmPropertiesEXT drm = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT };
	VkPhysicalDeviceProperties2 is = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
		.pNext = &drm };

	*other = 0;
	if (!known)
		return 0;
	vkGetPhysicalDeviceProperties2(d, &is);
	if (drm.hasPrimary)
		*other = makedev(drm.primaryMajor, drm.primaryMinor);
	return drm.hasRender ? makedev(drm.renderMajor, drm.renderMinor) :
	    drm.hasPrimary ? makedev(drm.primaryMajor, drm.primaryMinor) : 0;
}

/* Take the one that the other desktop uses, or else the fastest. */
static bool
physical_find(uint64_t device, bool any)
{
	VkPhysicalDevice all[16];
	uint32_t n = 16, i;
	int best = 0;

	if (vkEnumeratePhysicalDevices(g.instance, &n, all) < 0)
		return false;
	for (i = 0; i < n; i++) {
		VkPhysicalDeviceProperties is;
		VkExtensionProperties *more;
		uint32_t count;
		uint64_t number, other;
		int points;

		vkGetPhysicalDeviceProperties(all[i], &is);
		if (is.apiVersion < VK_API_VERSION_1_1 || family_of(all[i]) < 0)
			continue;
		if (is.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && !any)
			continue;
		more = extensions_of(all[i], &count);
		number = number_of(all[i], has(more, count,
		    VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME), &other);
		points = is.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 1 :
		    is.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4 :
		    is.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ?
		    3 : 2;
		if (device != 0 && (number == device || other == device))
			points += 10;
		if (points > best) {
			best = points;
			g.physical = all[i];
			g.device_number = number;
			g.largest = (int)is.limits.maxImageDimension2D;
			g.step = is.limits.minStorageBufferOffsetAlignment;
			g.step = g.step < 16 ? 16 : g.step;
			snprintf(g.name, sizeof(g.name), "%s", is.deviceName);
			g.sharing = has(more, count,
			    VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) &&
			    has(more, count,
			    VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
			g.orders = g.sharing && has(more, count,
			    VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME) &&
			    has(more, count,
			    VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME);
			g.foreign = has(more, count,
			    VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);
		}
		free(more);
	}
	return best > 0;
}

static bool
device_make(void)
{
	const char *names[8];
	uint32_t n = 0;
	float first = 1;
	VkDeviceQueueCreateInfo queue = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
		.queueCount = 1, .pQueuePriorities = &first };
	VkDeviceCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
		.queueCreateInfoCount = 1, .pQueueCreateInfos = &queue,
		.ppEnabledExtensionNames = names };

	if (g.sharing) {
		names[n++] = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
		names[n++] = VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME;
	}
	if (g.orders) {
		names[n++] = VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME;
		names[n++] = VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME;
	}
	if (g.foreign)
		names[n++] = VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME;
	info.enabledExtensionCount = n;
	g.family = (uint32_t)family_of(g.physical);
	queue.queueFamilyIndex = g.family;
	if (vkCreateDevice(g.physical, &info, NULL, &g.device) != VK_SUCCESS) {
		g.device = VK_NULL_HANDLE;
		return false;
	}
#define LOAD(name) \
	vk##name = (PFN_vk##name)vkGetDeviceProcAddr(g.device, "vk" #name); \
	if (vk##name == NULL) \
		return false;
	FOR_DEVICE(LOAD)
	if (g.sharing) {
		FOR_SHARING(LOAD)
	}
	if (g.orders) {
		LOAD(GetImageDrmFormatModifierPropertiesEXT)
	}
#undef LOAD
	vkGetDeviceQueue(g.device, g.family, 0, &g.queue);
	vkGetPhysicalDeviceMemoryProperties(g.physical, &g.memory);
	return true;
}

static bool
layouts_make(void)
{
	VkDescriptorSetLayoutBinding slots[5];
	VkDescriptorSetLayoutCreateInfo sets = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.pBindings = slots };
	VkPushConstantRange push = { VK_SHADER_STAGE_VERTEX_BIT |
	    VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128 };
	VkPipelineLayoutCreateInfo layout = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.setLayoutCount = 1, .pushConstantRangeCount = 1,
		.pPushConstantRanges = &push };
	uint32_t i;

	for (i = 0; i < 5; i++)
		slots[i] = (VkDescriptorSetLayoutBinding){ .binding = i,
		    .descriptorType = i < 3 ?
		    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER :
		    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
		    .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
	sets.bindingCount = 1;
	if (vkCreateDescriptorSetLayout(g.device, &sets, NULL, &g.one) !=
	    VK_SUCCESS)
		return false;
	sets.bindingCount = 5;
	if (vkCreateDescriptorSetLayout(g.device, &sets, NULL, &g.many) !=
	    VK_SUCCESS)
		return false;
	layout.pSetLayouts = &g.one;
	if (vkCreatePipelineLayout(g.device, &layout, NULL, &g.with_one) !=
	    VK_SUCCESS)
		return false;
	layout.pSetLayouts = &g.many;
	return vkCreatePipelineLayout(g.device, &layout, NULL, &g.with_many) ==
	    VK_SUCCESS;
}

static bool
pass_make(void)
{
	VkAttachmentDescription color = { .format = COLORS,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		.initialLayout = TARGET, .finalLayout = TARGET };
	VkAttachmentReference to = { 0, TARGET };
	VkSubpassDescription sub = {
		.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
		.colorAttachmentCount = 1, .pColorAttachments = &to };
	VkRenderPassCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
		.attachmentCount = 1, .pAttachments = &color,
		.subpassCount = 1, .pSubpasses = &sub };

	return vkCreateRenderPass(g.device, &info, NULL, &g.pass) ==
	    VK_SUCCESS;
}

static VkShaderModule
shader(const uint32_t *code, size_t size)
{
	VkShaderModuleCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.codeSize = size, .pCode = code };
	VkShaderModule m = VK_NULL_HANDLE;

	(void)vkCreateShaderModule(g.device, &info, NULL, &m);
	return m;
}

static bool
pipes_make(void)
{
	VkPipelineShaderStageCreateInfo stages[2] = {
		{ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		    .stage = VK_SHADER_STAGE_VERTEX_BIT, .pName = "main" },
		{ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		    .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .pName = "main" } };
	VkPipelineVertexInputStateCreateInfo input = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	VkPipelineInputAssemblyStateCreateInfo corners = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP };
	VkPipelineViewportStateCreateInfo view = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.viewportCount = 1, .scissorCount = 1 };
	VkPipelineRasterizationStateCreateInfo raster = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.polygonMode = VK_POLYGON_MODE_FILL,
		.cullMode = VK_CULL_MODE_NONE, .lineWidth = 1 };
	VkPipelineMultisampleStateCreateInfo samples = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
	/* Colors are multiplied by their alpha already. */
	VkPipelineColorBlendAttachmentState over = { .blendEnable = VK_TRUE,
		.srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		.colorBlendOp = VK_BLEND_OP_ADD,
		.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		.alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = 0xf };
	VkPipelineColorBlendStateCreateInfo blend = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1, .pAttachments = &over };
	VkDynamicState later[] = { VK_DYNAMIC_STATE_VIEWPORT,
		VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dynamic = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.dynamicStateCount = 2, .pDynamicStates = later };
	VkGraphicsPipelineCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.stageCount = 2, .pStages = stages, .pVertexInputState = &input,
		.pInputAssemblyState = &corners, .pViewportState = &view,
		.pRasterizationState = &raster, .pMultisampleState = &samples,
		.pColorBlendState = &blend, .pDynamicState = &dynamic,
		.renderPass = g.pass };
	static const struct {
		const uint32_t *code;
		size_t size;
	} frags[DRAWS] = {
		[DRAW_PICTURE] = { picture_frag, sizeof(picture_frag) },
		[DRAW_BOX] = { box_frag, sizeof(box_frag) },
		[DRAW_SHADOW] = { shadow_frag, sizeof(shadow_frag) },
		[DRAW_PLANET] = { planet_frag, sizeof(planet_frag) },
		[DRAW_ROCK] = { rock_frag, sizeof(rock_frag) },
	};
	VkShaderModule quad = shader(quad_vert, sizeof(quad_vert));
	bool fine = quad != VK_NULL_HANDLE;
	int i;

	stages[0].module = quad;
	for (i = 0; i < DRAWS && fine; i++) {
		VkShaderModule m = shader(frags[i].code, frags[i].size);

		stages[1].module = m;
		info.layout = i >= DRAW_PLANET ? g.with_many : g.with_one;
		fine = m != VK_NULL_HANDLE && vkCreateGraphicsPipelines(
		    g.device, VK_NULL_HANDLE, 1, &info, NULL, &g.pipes[i]) ==
		    VK_SUCCESS;
		vkDestroyShaderModule(g.device, m, NULL);
	}
	vkDestroyShaderModule(g.device, quad, NULL);
	return fine;
}

static bool
rest_make(void)
{
	VkCommandPoolCreateInfo pool = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
		.queueFamilyIndex = g.family };
	VkCommandBufferAllocateInfo lists = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = 2 };
	VkFenceCreateInfo fence = {
		.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
	VkSamplerCreateInfo sampler = {
		.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
		.magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
		.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
	VkCommandBuffer both[2];

	if (vkCreateCommandPool(g.device, &pool, NULL, &g.commands) !=
	    VK_SUCCESS)
		return false;
	lists.commandPool = g.commands;
	if (vkAllocateCommandBuffers(g.device, &lists, both) != VK_SUCCESS)
		return false;
	g.early = both[0];
	g.then = both[1];
	if (vkCreateFence(g.device, &fence, NULL, &g.fence) != VK_SUCCESS ||
	    vkCreateSampler(g.device, &sampler, NULL, &g.sampler) !=
	    VK_SUCCESS)
		return false;
	sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
	return vkCreateSampler(g.device, &sampler, NULL, &g.exact) ==
	    VK_SUCCESS;
}

bool
gpu_start(uint64_t device)
{
	const char *wish = getenv("BDE_GPU");
	bool any = wish != NULL && strcmp(wish, "any") == 0;
	VkApplicationInfo app = {
		.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pApplicationName = "bryair-desktop",
		.apiVersion = VK_API_VERSION_1_1 };
	VkInstanceCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
		.pApplicationInfo = &app };
	PFN_vkGetInstanceProcAddr get;
	PFN_vkCreateInstance create;

	if (g.on || (wish != NULL && strcmp(wish, "off") == 0))
		return g.on;
	gpu_stop();
	g.lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (g.lib == NULL)
		return false;
	*(void **)&get = dlsym(g.lib, "vkGetInstanceProcAddr");
	create = get == NULL ? NULL : (PFN_vkCreateInstance)get(VK_NULL_HANDLE,
	    "vkCreateInstance");
	if (create == NULL || create(&info, NULL, &g.instance) != VK_SUCCESS) {
		g.instance = VK_NULL_HANDLE;
		gpu_stop();
		return false;
	}
#define LOAD(name) \
	vk##name = (PFN_vk##name)get(g.instance, "vk" #name); \
	if (vk##name == NULL) { \
		g.instance = VK_NULL_HANDLE; \
		gpu_stop(); \
		return false; \
	}
	FOR_INSTANCE(LOAD)
#undef LOAD
	if (!physical_find(device, any) || !device_make() || !layouts_make() ||
	    !pass_make() || !pipes_make() || !rest_make()) {
		gpu_stop();
		return false;
	}
	kinds_find();
	painter = &card_painter;
	g.on = true;
	return true;
}

/* Surfaces still know their cards afterwards, but these are only empty shells
 * then: gpu_forget frees them. */
void
gpu_stop(void)
{
	struct gpu_planet *p;
	struct gpu_out *o;
	struct sets *s;
	struct card *c;
	int i;

	g.on = false;
	if (g.device != VK_NULL_HANDLE && vkDestroyDevice != NULL) {
		if (vkDeviceWaitIdle != NULL)
			(void)vkDeviceWaitIdle(g.device);
		if (vkCreateFence == NULL || vkCmdDraw == NULL)
			goto device;	/* it has nothing yet */
		clean_up();
		for (p = g.planets; p != NULL; p = p->next) {
			vkDestroyDescriptorPool(g.device, p->pool, NULL);
			vkDestroyBuffer(g.device, p->buffer, NULL);
			vkFreeMemory(g.device, p->memory, NULL);
			p->at = NULL;
		}
		for (o = g.outs; o != NULL; o = o->next) {
			out_end(o);
			o->at = NULL;
		}
		for (c = g.cards; c != NULL; c = c->next) {
			vkDestroyFramebuffer(g.device, c->frame, NULL);
			vkDestroyImageView(g.device, c->view, NULL);
			vkDestroyImage(g.device, c->image, NULL);
			vkFreeMemory(g.device, c->memory, NULL);
			c->at = NULL;
		}
		while ((s = g.sets) != NULL) {
			g.sets = s->next;
			vkDestroyDescriptorPool(g.device, s->pool, NULL);
			free(s);
		}
		chunks_free(0);
		vkDestroySampler(g.device, g.sampler, NULL);
		vkDestroySampler(g.device, g.exact, NULL);
		vkDestroyFence(g.device, g.fence, NULL);
		vkDestroyCommandPool(g.device, g.commands, NULL);
		for (i = 0; i < DRAWS; i++)
			vkDestroyPipeline(g.device, g.pipes[i], NULL);
		vkDestroyRenderPass(g.device, g.pass, NULL);
		vkDestroyPipelineLayout(g.device, g.with_one, NULL);
		vkDestroyPipelineLayout(g.device, g.with_many, NULL);
		vkDestroyDescriptorSetLayout(g.device, g.one, NULL);
		vkDestroyDescriptorSetLayout(g.device, g.many, NULL);
device:
		vkDestroyDevice(g.device, NULL);
	}
	if (g.instance != VK_NULL_HANDLE)
		vkDestroyInstance(g.instance, NULL);
	/* The library stays: some drivers don't like to go. */
	memset(&g, 0, sizeof(g));
}
