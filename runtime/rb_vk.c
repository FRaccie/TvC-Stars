/* Vulkan 1.3 back end: dynamic rendering, extended dynamic state, push descriptors, persistent mapped rings, SPIR-V from the
   shared GLSL via glslang (worker threads), pipeline + SPIR-V caches in shadercache\. Falls back to OpenGL when unavailable. */
#include "rb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef TVC_VK
int gx_spirv(const char*s,int f,uint32_t**o,size_t*n){(void)s;(void)f;(void)o;(void)n;return 0;}
static int vk_init0(HWND h,int s,int m){(void)h;(void)s;(void)m;return 0;}
const RB rb_vk={"Vulkan",vk_init0};
#else
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
uint64_t rt_tb(void);

/* ---------- loader ---------- */
#define VKG(n) static PFN_##n n;
#define VK_FUNCS(X) X(vkCreateInstance)X(vkEnumerateInstanceVersion)
#define VK_IFUNCS(X) X(vkDestroySurfaceKHR)X(vkEnumeratePhysicalDevices)X(vkGetPhysicalDeviceProperties)X(vkGetPhysicalDeviceQueueFamilyProperties)X(vkGetPhysicalDeviceMemoryProperties)\
 X(vkGetPhysicalDeviceFeatures2)X(vkCreateDevice)X(vkGetDeviceProcAddr)X(vkCreateWin32SurfaceKHR)X(vkGetPhysicalDeviceSurfaceSupportKHR)X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)\
 X(vkGetPhysicalDeviceSurfaceFormatsKHR)X(vkGetPhysicalDeviceSurfacePresentModesKHR)X(vkEnumerateDeviceExtensionProperties)
#define VK_DFUNCS(X) X(vkGetDeviceQueue)X(vkCreateSwapchainKHR)X(vkDestroySwapchainKHR)X(vkGetSwapchainImagesKHR)X(vkAcquireNextImageKHR)X(vkQueuePresentKHR)X(vkQueueSubmit)X(vkGetFenceStatus)\
 X(vkDeviceWaitIdle)X(vkQueueWaitIdle)X(vkCreateCommandPool)X(vkAllocateCommandBuffers)X(vkBeginCommandBuffer)X(vkEndCommandBuffer)X(vkResetCommandBuffer)X(vkCreateFence)X(vkWaitForFences)X(vkResetFences)\
 X(vkCreateSemaphore)X(vkDestroySemaphore)X(vkCreateBuffer)X(vkDestroyBuffer)X(vkGetBufferMemoryRequirements)X(vkAllocateMemory)X(vkFreeMemory)X(vkBindBufferMemory)X(vkMapMemory)\
 X(vkCreateImage)X(vkDestroyImage)X(vkGetImageMemoryRequirements)X(vkBindImageMemory)X(vkCreateImageView)X(vkDestroyImageView)X(vkCreateSampler)X(vkCreateShaderModule)\
 X(vkCreateDescriptorSetLayout)X(vkCreatePipelineLayout)X(vkCreateGraphicsPipelines)X(vkCreatePipelineCache)X(vkGetPipelineCacheData)\
 X(vkCmdBeginRendering)X(vkCmdEndRendering)X(vkCmdPipelineBarrier2)X(vkCmdBindPipeline)X(vkCmdBindVertexBuffers)X(vkCmdBindIndexBuffer)X(vkCmdDrawIndexed)X(vkCmdDraw)\
 X(vkCmdPushDescriptorSetKHR)X(vkCmdPushConstants)X(vkCmdSetViewport)X(vkCmdSetScissor)X(vkCmdSetCullMode)X(vkCmdSetFrontFace)X(vkCmdSetDepthTestEnable)X(vkCmdSetDepthWriteEnable)\
 X(vkCmdSetDepthCompareOp)X(vkCmdSetBlendConstants)X(vkCmdCopyBufferToImage)X(vkCmdBlitImage)X(vkCmdCopyImageToBuffer)X(vkCmdResolveImage)X(vkCmdClearAttachments)
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
VK_FUNCS(VKG)VK_IFUNCS(VKG)VK_DFUNCS(VKG)

static VkInstance inst;static VkPhysicalDevice pd;static VkDevice dev;static VkQueue q;static uint32_t qf;static VkSurfaceKHR surf;
static VkPhysicalDeviceProperties props;static VkPhysicalDeviceMemoryProperties mprops;static char gpu_s[300];
static int scale,EW,EH;static VkSampleCountFlagBits ms=VK_SAMPLE_COUNT_1_BIT;static float max_aniso=1;static VkDeviceSize ub_al=256,sb_al=256;
#define CHK(x) do{VkResult r_=(x);if(r_<0){fprintf(stderr,"[vk] %s failed: %d\n",#x,r_);return 0;}}while(0)

/* ---------- memory ---------- */
static int mem_type(uint32_t bits,VkMemoryPropertyFlags want,VkMemoryPropertyFlags avoid){for(uint32_t i=0;i<mprops.memoryTypeCount;i++)
 if((bits&(1u<<i))&&(mprops.memoryTypes[i].propertyFlags&want)==want&&!(mprops.memoryTypes[i].propertyFlags&avoid))return (int)i;return -1;}
/* images: sub-allocated from 64 MB blocks (first fit, merge on free); the allocation count limit is often 4096 */
typedef struct{VkDeviceSize o,s;}FR;typedef struct{VkDeviceMemory m;VkDeviceSize size;FR*fr;int nf,cap,mt;}BLK;static BLK blk[256];static int nblk;
typedef struct{int b;VkDeviceSize o,s;}AL;
static int blk_alloc(VkMemoryRequirements r,AL*a){int mt=mem_type(r.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,0);if(mt<0)return 0;
 {static uint32_t seen;if(!(seen&(1u<<mt))){seen|=1u<<mt;fprintf(stderr,"[vk] image memory type %d (bits %X)\n",mt,r.memoryTypeBits);}}
 for(int pass=0;pass<2;pass++){for(int b=0;b<nblk;b++){BLK*k=&blk[b];if(k->mt!=mt)continue;   /* a block only serves images of its own memory type (binding an image to another type is invalid: GPU hang on NVIDIA) */
   for(int i=0;i<k->nf;i++){VkDeviceSize o=(k->fr[i].o+r.alignment-1)&~(r.alignment-1);
    if(o+r.size<=k->fr[i].o+k->fr[i].s){VkDeviceSize e=k->fr[i].o+k->fr[i].s,pre=o-k->fr[i].o;a->b=b;a->o=o;a->s=r.size;
     if(pre){k->fr[i].s=pre;if(o+r.size<e){if(k->nf==k->cap){k->cap*=2;k->fr=realloc(k->fr,k->cap*sizeof(FR));}memmove(&k->fr[i+2],&k->fr[i+1],(k->nf-i-1)*sizeof(FR));k->fr[i+1].o=o+r.size;k->fr[i+1].s=e-o-r.size;k->nf++;}}
     else if(o+r.size<e){k->fr[i].o=o+r.size;k->fr[i].s=e-o-r.size;}else{memmove(&k->fr[i],&k->fr[i+1],(k->nf-i-1)*sizeof(FR));k->nf--;}return 1;}}}
  if(pass||nblk==256)break;VkDeviceSize bs=64ull<<20;if(r.size>bs)bs=(r.size+(1<<20))&~((VkDeviceSize)(1<<20)-1);
  VkMemoryAllocateInfo ai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,0,bs,(uint32_t)mt};BLK*k=&blk[nblk];if(vkAllocateMemory(dev,&ai,0,&k->m)!=VK_SUCCESS)return 0;
  k->size=bs;k->mt=mt;k->cap=64;k->fr=malloc(k->cap*sizeof(FR));k->fr[0].o=0;k->fr[0].s=bs;k->nf=1;nblk++;}return 0;}
static void blk_free(AL a){BLK*k=&blk[a.b];int i=0;while(i<k->nf&&k->fr[i].o<a.o)i++;
 if(k->nf==k->cap){k->cap*=2;k->fr=realloc(k->fr,k->cap*sizeof(FR));}memmove(&k->fr[i+1],&k->fr[i],(k->nf-i)*sizeof(FR));k->fr[i].o=a.o;k->fr[i].s=a.s;k->nf++;
 if(i+1<k->nf&&k->fr[i].o+k->fr[i].s==k->fr[i+1].o){k->fr[i].s+=k->fr[i+1].s;memmove(&k->fr[i+1],&k->fr[i+2],(k->nf-i-2)*sizeof(FR));k->nf--;}
 if(i>0&&k->fr[i-1].o+k->fr[i-1].s==k->fr[i].o){k->fr[i-1].s+=k->fr[i].s;memmove(&k->fr[i],&k->fr[i+1],(k->nf-i-1)*sizeof(FR));k->nf--;}}

/* ---------- frames / submission ---------- */
#define NF 2
typedef struct{VkCommandBuffer cb;VkFence f;uint64_t serial;}FRM;static FRM fr[NF];static int fi;static VkCommandBuffer cb;static uint64_t cur_serial=1,done_serial;
static VkSemaphore acq_sem[NF],ren_sem[8];static int acquired,acq_waited;static uint32_t ai;
typedef struct{int kind;uint64_t serial;VkImage img;VkImageView view;AL al;VkPipeline p;VkBuffer b;VkDeviceMemory m;}GB;static GB*gb;static int ngb,gbcap;
static void garbage(GB g){g.serial=cur_serial;if(ngb==gbcap){gbcap=gbcap?gbcap*2:256;gb=realloc(gb,gbcap*sizeof(GB));}gb[ngb++]=g;}
static void collect(void){int j=0;for(int i=0;i<ngb;i++){GB*g=&gb[i];if(g->serial<=done_serial){if(g->view)vkDestroyImageView(dev,g->view,0);if(g->img)vkDestroyImage(dev,g->img,0);if(g->al.s)blk_free(g->al);}else gb[j++]=*g;}ngb=j;}
static int vk_ckp;static PFN_vkCmdSetCheckpointNV pSetCkp;static PFN_vkGetQueueCheckpointDataNV pGetCkp;
typedef struct{uint32_t id,ni,nv,fr,kind,a,b,tm;uint64_t p,vo;float vp[4];int sc[4];uint32_t tx[4][4];float vp4[4][3];uint32_t mi;float m[12];}CkI;static CkI cki[4096];static uint32_t ck_n;
static CkI*ck_mark(VkCommandBuffer c,uint32_t kind,uint32_t a,uint32_t b){if(!vk_ckp)return 0;uint32_t id=++ck_n;CkI*k=&cki[id&4095];memset(k,0,sizeof*k);k->id=id;k->kind=kind;k->a=a;k->b=b;extern uint32_t g_frames;k->fr=g_frames;pSetCkp(c,(void*)(uintptr_t)id);return k;}   /* per-draw info for the GPU checkpoints */
volatile int g_rb_lost;
/* every recording call must come from one thread: a second thread writing into the command buffer corrupts it (GPU hang) */
static uint32_t g_frames_ext(void){extern uint32_t g_frames;return g_frames;}static DWORD own_tid;static volatile LONG xthr;
static void thr_chk(const char*f){DWORD t=GetCurrentThreadId();if(!own_tid)own_tid=t;else if(t!=own_tid&&InterlockedIncrement(&xthr)<=20)fprintf(stderr,"[vkthr] %s called from thread %lu (owner %lu) frame %u\n",f,t,own_tid,g_frames_ext());}
/* GPU fault diagnosis: driver-reported fault addresses + log of every memory binding, so a fault maps to the object (and whether it was already freed) */
typedef struct{uint64_t a,sz,h;uint32_t ot,ty,fr;uint64_t ser;}AB;static AB abl[1<<18];static volatile LONG abn;static int vk_dfault;static PFN_vkGetDeviceFaultInfoEXT pFault;
static VkBool32 VKAPI_PTR dbg_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sv,VkDebugUtilsMessageTypeFlagsEXT ty,const VkDebugUtilsMessengerCallbackDataEXT*cd,void*u){(void)sv;(void)u;
 if(ty&VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT){for(const VkBaseInStructure*p=cd->pNext;p;p=p->pNext)if(p->sType==VK_STRUCTURE_TYPE_DEVICE_ADDRESS_BINDING_CALLBACK_DATA_EXT){const VkDeviceAddressBindingCallbackDataEXT*b=(const void*)p;
   AB*e=&abl[(InterlockedIncrement(&abn)-1)&((1<<18)-1)];e->a=b->baseAddress;e->sz=b->size;e->ty=b->bindingType;e->h=cd->objectCount?cd->pObjects[0].objectHandle:0;e->ot=cd->objectCount?(uint32_t)cd->pObjects[0].objectType:0;extern uint32_t g_frames;e->fr=g_frames;e->ser=cur_serial;}}
 return VK_FALSE;}
static void obj_name(uint64_t h,char*o);
static void fault_dump(void){if(!vk_dfault||!pFault)return;VkDeviceFaultCountsEXT c={VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};if(pFault(dev,&c,0)<0)return;
 VkDeviceFaultAddressInfoEXT ai[32];VkDeviceFaultVendorInfoEXT vi[16];if(c.addressInfoCount>32)c.addressInfoCount=32;if(c.vendorInfoCount>16)c.vendorInfoCount=16;c.vendorBinarySize=0;
 VkDeviceFaultInfoEXT fi2={VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};fi2.pAddressInfos=ai;fi2.pVendorInfos=vi;pFault(dev,&c,&fi2);
 fprintf(stderr,"[vkf] fault: %s (addresses %u, vendor %u, bindings logged %ld)\n",fi2.description,c.addressInfoCount,c.vendorInfoCount,abn);
 for(uint32_t i=0;i<c.vendorInfoCount;i++)fprintf(stderr,"[vkf] vendor %s code %llX data %llX\n",vi[i].description,(unsigned long long)vi[i].vendorFaultCode,(unsigned long long)vi[i].vendorFaultData);
 for(uint32_t i=0;i<c.addressInfoCount;i++){uint64_t a=ai[i].reportedAddress,pr=ai[i].addressPrecision?ai[i].addressPrecision:1,lo=a&~(pr-1),hi=lo+pr;
  fprintf(stderr,"[vkf] addr %llX type %d precision %llX\n",(unsigned long long)a,(int)ai[i].addressType,(unsigned long long)pr);
  LONG n=abn,first=n>(1<<18)?n-(1<<18):0;int shown=0;for(LONG k=n-1;k>=first&&shown<12;k--){AB*e=&abl[k&((1<<18)-1)];if(e->a<hi&&e->a+e->sz>lo){char nm[96];obj_name(e->h,nm);
    fprintf(stderr,"[vkf]   %s %llX+%llX objtype %u h %llX frame %u serial %llu -> %s\n",e->ty?"UNBIND":"bind",(unsigned long long)e->a,(unsigned long long)e->sz,e->ot,(unsigned long long)e->h,e->fr,(unsigned long long)e->ser,nm);shown++;}}
  if(!shown)fprintf(stderr,"[vkf]   no logged binding covers it\n");}}
static int vk_nerr;static void vk_err(const char*w,VkResult r){if(r==VK_ERROR_DEVICE_LOST){if(!g_rb_lost)fault_dump();g_rb_lost=1;}if(vk_nerr++<8){fprintf(stderr,"[vk] %s failed: %d%s\n",w,(int)r,r==VK_ERROR_DEVICE_LOST?" (device lost: driver reset the GPU)":"");
  if(r==VK_ERROR_DEVICE_LOST&&vk_ckp&&vk_nerr==1){uint32_t n=0;pGetCkp(q,&n,0);VkCheckpointDataNV cd[16];for(uint32_t i=0;i<16;i++)cd[i]=(VkCheckpointDataNV){VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV};if(n>16)n=16;pGetCkp(q,&n,cd);
   {uint32_t lo=~0u,hi=0;for(uint32_t i=0;i<n;i++){uint32_t id=(uint32_t)(uintptr_t)cd[i].pCheckpointMarker;if(id<lo)lo=id;if(id>hi)hi=id;}
    if(hi>lo&&hi-lo<4000)for(uint32_t id=lo;id<=hi;id++){CkI*c=&cki[id&4095];if(c->id!=id)continue;static const char*kn[]={"?","draw","efbcopy","upload","mips","clear"};
     if(c->kind!=1){fprintf(stderr,"[vkd] %u %s %u %X\n",id,kn[c->kind<6?c->kind:0],c->a,c->b);continue;}
     fprintf(stderr,"[vkd] %u draw ni %u nv %u vp %.0f,%.0f %.0fx%.0f pipe %llX tm %X",id,c->ni,c->nv,c->vp[0],c->vp[1],c->vp[2],c->vp[3],(unsigned long long)c->p,c->tm);
     for(int j=0;j<4;j++)if(c->tx[j][0])fprintf(stderr," [t%u %ux%u lay %u fmt %u lv %u]",c->tx[j][0],c->tx[j][1],c->tx[j][2],c->tx[j][3]&0xFFFF,c->tx[j][3]>>24,(c->tx[j][3]>>16)&255);
     if(c->nv&&c->nv<=4){fprintf(stderr," mi %u pos",c->mi);for(uint32_t i=0;i<c->nv;i++)fprintf(stderr," (%g,%g,%g)",c->vp4[i][0],c->vp4[i][1],c->vp4[i][2]);fprintf(stderr," m");for(int j=0;j<12;j++)fprintf(stderr," %g",c->m[j]);}fprintf(stderr,"\n");}}
   for(uint32_t i=0;i<n;i++){uint32_t id=(uint32_t)(uintptr_t)cd[i].pCheckpointMarker;CkI*c=&cki[id&4095];fprintf(stderr,"[vk] checkpoint stage %X draw %u (last %u): %s ni %u pipe %llX vo %llu frame %u\n",(unsigned)cd[i].stage,id,ck_n,c->id==id?"":"(stale)",c->ni,(unsigned long long)c->p,(unsigned long long)c->vo,c->fr);}}
  fflush(stderr);}}
static void wait_slot(int s){if(fr[s].serial>done_serial){VkResult e=vkWaitForFences(dev,1,&fr[s].f,VK_TRUE,5000000000ull);if(e)vk_err("fence wait",e);if(fr[s].serial>done_serial)done_serial=fr[s].serial;}}
static void wait_serial(uint64_t s){for(int i=0;i<NF;i++)if(fr[i].serial&&fr[i].serial<=s)wait_slot(i);if(done_serial<s)done_serial=s;}
static void cb_begin(void){VkCommandBufferBeginInfo bi={VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,0,VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};vkResetCommandBuffer(cb,0);vkBeginCommandBuffer(cb,&bi);}
static void end_rp(void);static void invalidate(void);
static void submit(int last){end_rp();vkEndCommandBuffer(cb);VkPipelineStageFlags ws=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT;
 VkSubmitInfo si={VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cb;
 if(acquired&&!acq_waited){si.waitSemaphoreCount=1;si.pWaitSemaphores=&acq_sem[fi];si.pWaitDstStageMask=&ws;acq_waited=1;}
 if(last&&acquired){si.signalSemaphoreCount=1;si.pSignalSemaphores=&ren_sem[ai];}
 vkResetFences(dev,1,&fr[fi].f);{VkResult e=vkQueueSubmit(q,1,&si,fr[fi].f);if(e<0)vk_err("submit",e);static int idl=-1;if(idl<0)idl=getenv("TVC_VKIDLE")!=0;if(idl)vkQueueWaitIdle(q);}fr[fi].serial=cur_serial++;}
/* submit what is recorded and wait (ring overflow, screenshot) */
static void flush_wait(void){submit(0);wait_slot(fi);cb_begin();invalidate();}

/* ---------- rings (host visible, persistently mapped) ---------- */
typedef struct{VkBuffer b;VkDeviceMemory m;uint8_t*p;VkDeviceSize sz,ofs;uint64_t seg_ser[3];int seg;}RING;static RING rv,ri,ru,rs;
static int ring_init(RING*r,VkDeviceSize sz,VkBufferUsageFlags us){r->sz=sz;VkBufferCreateInfo bi={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,0,0,sz,us};CHK(vkCreateBuffer(dev,&bi,0,&r->b));
 VkMemoryRequirements mr;vkGetBufferMemoryRequirements(dev,r->b,&mr);int mt=-1;
 if(us!=VK_BUFFER_USAGE_TRANSFER_SRC_BIT&&!getenv("TVC_VKNOREBAR")){for(uint32_t i=0;i<mprops.memoryTypeCount;i++){VkMemoryPropertyFlags f=mprops.memoryTypes[i].propertyFlags;uint32_t h=mprops.memoryTypes[i].heapIndex;
   if((mr.memoryTypeBits&(1u<<i))&&(f&7)==7&&mprops.memoryHeaps[h].size>(512ull<<20)){mt=(int)i;break;}}}   /* resizable BAR: device local + host visible */
 if(mt<0)mt=mem_type(mr.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,0);if(mt<0)return 0;
 VkMemoryAllocateInfo ma={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,0,mr.size,(uint32_t)mt};CHK(vkAllocateMemory(dev,&ma,0,&r->m));CHK(vkBindBufferMemory(dev,r->b,r->m,0));
 CHK(vkMapMemory(dev,r->m,0,sz,0,(void**)&r->p));return 1;}
static VkDeviceSize ring_put(RING*r,const void*d,VkDeviceSize n,VkDeviceSize al){VkDeviceSize o=(r->ofs+al-1)&~(al-1),ss=(r->sz/3)&~(VkDeviceSize)255;   /* segment starts must stay aligned (sz/3 is not: misaligned vertex/index/uniform offsets hung the GPU) */
 if(o+n>ss*3)o=ss*3;else if(o/ss!=(o+n-1)/ss)o=((o+n-1)/ss)*ss;int ns=(int)(o/ss);
 if(ns!=r->seg){if(ns>2){ns=0;o=0;}
  uint64_t s=r->seg_ser[ns];if(s&&s>done_serial){if(s>=cur_serial)flush_wait();else wait_serial(s);}r->seg=ns;}
 r->seg_ser[ns]=cur_serial;if(d)memcpy(r->p+o,d,n);r->ofs=o+n;return o;}

/* ---------- images ---------- */
typedef struct{VkImage img;VkImageView view;AL al;int w,h,lv,fmt;VkImageLayout lay;}VT;static VT*vt;static uint32_t vtcap;uint32_t nvt;static uint32_t*vfree;static uint32_t nvfree;
static int img_make(VT*t,VkFormat f,int w,int h,int lv,VkSampleCountFlagBits s,VkImageUsageFlags us,VkImageAspectFlags asp,int r8){
 VkImageCreateInfo ci={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,0,0,VK_IMAGE_TYPE_2D,f,{(uint32_t)w,(uint32_t)h,1},(uint32_t)lv,1,s,VK_IMAGE_TILING_OPTIMAL,us,VK_SHARING_MODE_EXCLUSIVE,0,0,VK_IMAGE_LAYOUT_UNDEFINED};
 CHK(vkCreateImage(dev,&ci,0,&t->img));VkMemoryRequirements mr;vkGetImageMemoryRequirements(dev,t->img,&mr);if(!blk_alloc(mr,&t->al))return 0;CHK(vkBindImageMemory(dev,t->img,blk[t->al.b].m,t->al.o));
 VkImageViewCreateInfo vi={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,0,0,t->img,VK_IMAGE_VIEW_TYPE_2D,f};
 if(r8){vi.components.r=vi.components.g=vi.components.b=vi.components.a=VK_COMPONENT_SWIZZLE_R;}
 vi.subresourceRange.aspectMask=asp;vi.subresourceRange.levelCount=(uint32_t)lv;vi.subresourceRange.layerCount=1;CHK(vkCreateImageView(dev,&vi,0,&t->view));
 t->w=w;t->h=h;t->lv=lv;t->lay=VK_IMAGE_LAYOUT_UNDEFINED;return 1;}
static void barrier(VkImage img,VkImageAspectFlags asp,VkImageLayout from,VkImageLayout to,int lv0,int nlv){
 VkImageMemoryBarrier2 b={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};b.srcStageMask=b.dstStageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
 b.srcAccessMask=VK_ACCESS_2_MEMORY_WRITE_BIT;b.dstAccessMask=VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT;b.oldLayout=from;b.newLayout=to;
 b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=img;b.subresourceRange.aspectMask=asp;b.subresourceRange.baseMipLevel=(uint32_t)lv0;b.subresourceRange.levelCount=nlv<0?VK_REMAINING_MIP_LEVELS:(uint32_t)nlv;b.subresourceRange.layerCount=1;
 VkDependencyInfo di={VK_STRUCTURE_TYPE_DEPENDENCY_INFO};di.imageMemoryBarrierCount=1;di.pImageMemoryBarriers=&b;vkCmdPipelineBarrier2(cb,&di);}
static void to_layout(VT*t,VkImageLayout l){if(t->lay!=l){end_rp();barrier(t->img,VK_IMAGE_ASPECT_COLOR_BIT,t->lay,l,0,-1);t->lay=l;}}

/* ---------- EFB ---------- */
static VT efb_c,efb_d,efb_r;static int efb_dirty;   /* efb_r: single-sample copy source (resolve target when MSAA) */
static int in_rp;static VkImageView rp_view;
static void begin_rp(void){if(in_rp)return;if(efb_c.lay!=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL){barrier(efb_c.img,VK_IMAGE_ASPECT_COLOR_BIT,efb_c.lay,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,0,1);efb_c.lay=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;}
 if(efb_d.lay!=VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL){barrier(efb_d.img,VK_IMAGE_ASPECT_DEPTH_BIT,efb_d.lay,VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,0,1);efb_d.lay=VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;}
 VkRenderingAttachmentInfo ca={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO},da={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
 ca.imageView=efb_c.view;ca.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;ca.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;ca.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
 da.imageView=efb_d.view;da.imageLayout=VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;da.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;da.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
 VkRenderingInfo ri2={VK_STRUCTURE_TYPE_RENDERING_INFO};ri2.renderArea.extent.width=(uint32_t)EW;ri2.renderArea.extent.height=(uint32_t)EH;ri2.layerCount=1;ri2.colorAttachmentCount=1;ri2.pColorAttachments=&ca;ri2.pDepthAttachment=&da;
 vkCmdBeginRendering(cb,&ri2);in_rp=1;rp_view=efb_c.view;}
static void end_rp(void){if(in_rp){vkCmdEndRendering(cb);in_rp=0;}}
/* EFB -> single sample, shader readable */
static VT*efb_src(void){if(ms==VK_SAMPLE_COUNT_1_BIT){to_layout(&efb_c,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);return &efb_c;}
 if(efb_dirty){end_rp();barrier(efb_c.img,VK_IMAGE_ASPECT_COLOR_BIT,efb_c.lay,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,1);efb_c.lay=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  barrier(efb_r.img,VK_IMAGE_ASPECT_COLOR_BIT,efb_r.lay,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,1);efb_r.lay=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  VkImageResolve rr={{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{(uint32_t)EW,(uint32_t)EH,1}};
  vkCmdResolveImage(cb,efb_c.img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,efb_r.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&rr);efb_dirty=0;}
 to_layout(&efb_r,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);return &efb_r;}

/* ---------- shaders ---------- */
static INIT_ONCE gl_once=INIT_ONCE_STATIC_INIT;static BOOL CALLBACK gl_init1(PINIT_ONCE o,PVOID p,PVOID*c){(void)o;(void)p;(void)c;glslang_initialize_process();return TRUE;}
int gx_spirv(const char*src,int frag,uint32_t**out,size_t*nw){InitOnceExecuteOnce(&gl_once,gl_init1,0,0);glslang_stage_t st=frag?GLSLANG_STAGE_FRAGMENT:GLSLANG_STAGE_VERTEX;glslang_input_t in={0};in.language=GLSLANG_SOURCE_GLSL;in.stage=st;in.client=GLSLANG_CLIENT_VULKAN;
 in.client_version=GLSLANG_TARGET_VULKAN_1_3;in.target_language=GLSLANG_TARGET_SPV;in.target_language_version=GLSLANG_TARGET_SPV_1_5;in.code=src;in.default_version=450;in.default_profile=GLSLANG_NO_PROFILE;
 in.messages=GLSLANG_MSG_DEFAULT_BIT;in.resource=glslang_default_resource();glslang_shader_t*sh=glslang_shader_create(&in);int ok=0;
 if(glslang_shader_preprocess(sh,&in)&&glslang_shader_parse(sh,&in)){glslang_program_t*p=glslang_program_create();glslang_program_add_shader(p,sh);
  if(glslang_program_link(p,GLSLANG_MSG_SPV_RULES_BIT|GLSLANG_MSG_VULKAN_RULES_BIT)){glslang_program_SPIRV_generate(p,st);*nw=glslang_program_SPIRV_get_size(p);*out=malloc(*nw*4);glslang_program_SPIRV_get(p,*out);ok=1;}
  else fprintf(stderr,"[vk] link: %s\n",glslang_program_get_info_log(p));glslang_program_delete(p);}
 else fprintf(stderr,"[vk] glsl: %s\n",glslang_shader_get_info_log(sh));glslang_shader_delete(sh);return ok;}
static VkShaderModule module(const uint32_t*w,size_t nw){VkShaderModuleCreateInfo ci={VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,0,0,nw*4,w};VkShaderModule m=0;vkCreateShaderModule(dev,&ci,0,&m);return m;}
static VkShaderModule glsl_module(const char*src,glslang_stage_t st){uint32_t*w;size_t n;if(!gx_spirv(src,st==GLSLANG_STAGE_FRAGMENT,&w,&n))return 0;VkShaderModule m=module(w,n);free(w);return m;}

/* ---------- pipelines ---------- */
static VkDescriptorSetLayout dsl_main,dsl_post;static VkPipelineLayout pl_main,pl_post;static VkPipelineCache pcache;static char pc_path[MAX_PATH];static volatile LONG pc_new;
static VkShaderModule vs_main,fs_uber[2],vs_post,fs_conv,fs_pres,fs_menu;static VkPipeline p_conv,p_pres,p_menu;static VkFormat sc_fmt;
static const VkBlendFactor BFV[11]={VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_SRC_COLOR,VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,VK_BLEND_FACTOR_DST_COLOR,VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
 VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_FACTOR_DST_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,VK_BLEND_FACTOR_CONSTANT_ALPHA};
/* blend key: ben|bs<<1|bd<<5|bas<<9|bad<<13|beq<<17|cmask<<18 */
static uint32_t bkey(const RState*s){return s->ben?(1u|s->bs<<1|s->bd<<5|s->bas<<9|s->bad<<13|(uint32_t)s->beq<<17|(uint32_t)s->cmask<<18):((uint32_t)s->cmask<<18);}
static VkPipeline make_pipe(VkShaderModule vs,VkShaderModule fs,VkPipelineLayout lay,int main,uint32_t bk,VkFormat cf,VkSampleCountFlagBits samples,int menu){
 VkPipelineShaderStageCreateInfo st[2]={{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,0,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main"},{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,0,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main"}};
 VkVertexInputBindingDescription vb={0,sizeof(Vtx),VK_VERTEX_INPUT_RATE_VERTEX};VkVertexInputAttributeDescription va[11]={{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,0,VK_FORMAT_R32G32B32_SFLOAT,12},
  {2,0,VK_FORMAT_R8G8B8A8_UNORM,24},{3,0,VK_FORMAT_R8G8B8A8_UNORM,28},{4,0,VK_FORMAT_R32G32B32A32_SFLOAT,32},{5,0,VK_FORMAT_R32G32B32A32_SFLOAT,48},{6,0,VK_FORMAT_R32G32B32A32_SFLOAT,64},
  {7,0,VK_FORMAT_R32G32B32A32_SFLOAT,80},{8,0,VK_FORMAT_R8G8B8A8_UINT,96},{9,0,VK_FORMAT_R8G8B8A8_UINT,100},{10,0,VK_FORMAT_R8G8B8A8_UINT,104}};
 VkPipelineVertexInputStateCreateInfo vi={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};if(main){vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&vb;vi.vertexAttributeDescriptionCount=11;vi.pVertexAttributeDescriptions=va;}
 VkPipelineInputAssemblyStateCreateInfo ia={VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,0,0,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
 VkPipelineViewportStateCreateInfo vp={VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,0,0,1,0,1,0};
 VkPipelineRasterizationStateCreateInfo rs2={VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};rs2.polygonMode=VK_POLYGON_MODE_FILL;rs2.lineWidth=1;rs2.cullMode=VK_CULL_MODE_NONE;rs2.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
 VkPipelineMultisampleStateCreateInfo msi={VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};msi.rasterizationSamples=samples;
 VkPipelineDepthStencilStateCreateInfo ds={VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};ds.depthCompareOp=VK_COMPARE_OP_ALWAYS;
 VkPipelineColorBlendAttachmentState ba={0};ba.colorWriteMask=main?(((bk>>18)&1)?7u:0u)|(((bk>>19)&1)?8u:0u):15u;
 if(main&&(bk&1)){ba.blendEnable=1;ba.srcColorBlendFactor=BFV[(bk>>1)&15];ba.dstColorBlendFactor=BFV[(bk>>5)&15];ba.srcAlphaBlendFactor=BFV[(bk>>9)&15];ba.dstAlphaBlendFactor=BFV[(bk>>13)&15];
  ba.colorBlendOp=ba.alphaBlendOp=((bk>>17)&1)?VK_BLEND_OP_REVERSE_SUBTRACT:VK_BLEND_OP_ADD;}
 if(menu){ba.blendEnable=1;ba.srcColorBlendFactor=VK_BLEND_FACTOR_ONE;ba.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;ba.srcAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;ba.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;}
 VkPipelineColorBlendStateCreateInfo cbs={VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};cbs.attachmentCount=1;cbs.pAttachments=&ba;
 VkDynamicState dyn[8]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,VK_DYNAMIC_STATE_CULL_MODE,VK_DYNAMIC_STATE_FRONT_FACE,VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,VK_DYNAMIC_STATE_BLEND_CONSTANTS};
 VkPipelineDynamicStateCreateInfo dy={VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,0,0,main?8u:2u,dyn};
 VkFormat df=VK_FORMAT_D32_SFLOAT;VkPipelineRenderingCreateInfo rci={VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};rci.colorAttachmentCount=1;rci.pColorAttachmentFormats=&cf;if(main)rci.depthAttachmentFormat=df;
 VkGraphicsPipelineCreateInfo pi={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,&rci};pi.stageCount=2;pi.pStages=st;pi.pVertexInputState=&vi;pi.pInputAssemblyState=&ia;pi.pViewportState=&vp;
 pi.pRasterizationState=&rs2;pi.pMultisampleState=&msi;pi.pDepthStencilState=&ds;pi.pColorBlendState=&cbs;pi.pDynamicState=&dy;pi.layout=lay;
 VkPipeline p=0;if(vkCreateGraphicsPipelines(dev,pcache,1,&pi,0,&p)!=VK_SUCCESS){fprintf(stderr,"[vk] pipeline failed\n");return 0;}InterlockedIncrement(&pc_new);return p;}
static void pcache_save(void){size_t n=0;if(vkGetPipelineCacheData(dev,pcache,&n,0)!=VK_SUCCESS||!n)return;void*d=malloc(n);if(vkGetPipelineCacheData(dev,pcache,&n,d)==VK_SUCCESS){FILE*f=fopen(pc_path,"wb");if(f){fwrite(d,1,n,f);fclose(f);}}free(d);}

/* main pipelines: key = program (0/1 uber, else spec module index+2) x blend key */
typedef struct{uint64_t k;VkPipeline p;volatile LONG st;}PE;static PE pe[16384];
static PE*pe_slot(uint64_t k){uint32_t h=(uint32_t)((k*0x9E3779B97F4A7C15ull)>>50);for(int t=0;t<16384;t++){PE*e=&pe[(h+t)&16383];if(e->k==k||!e->k)return e;}return 0;}

/* specialized fragment modules: built by worker threads; SPIR-V cached in shadercache\vk_spv.bin */
typedef struct{uint64_t h;VkShaderModule m;volatile LONG st;int idx;}SPV;static SPV spv[8192];static int nspv;static SPV*spv_idx[8192];
typedef struct{int kind;SPV*e;char*src;uint32_t*w;size_t nw;uint64_t pk;uint32_t bk;int early;}JOB;static JOB jq[32768];static volatile LONG jh,jt;
static CRITICAL_SECTION jcs;static CONDITION_VARIABLE jcv;static char spv_path[MAX_PATH];static uint64_t spv_key;static CRITICAL_SECTION fcs;static FILE*spv_out;static int sp_on;
static SPV*sp_slot(uint64_t h){uint32_t qq=(uint32_t)(h>>51);for(int t=0;t<8192;t++){SPV*c=&spv[(qq+t)&8191];if(c->h==h||!c->h)return c;}return 0;}
static void jpush(JOB j){EnterCriticalSection(&jcs);if(jh-jt<32768){jq[jh&32767]=j;jh++;WakeConditionVariable(&jcv);}LeaveCriticalSection(&jcs);}
static DWORD WINAPI worker(void*a){(void)a;for(;;){EnterCriticalSection(&jcs);while(jt==jh)SleepConditionVariableCS(&jcv,&jcs,INFINITE);JOB j=jq[jt&32767];jt++;LeaveCriticalSection(&jcs);
  if(j.kind==0){uint64_t t0=rt_tb();uint32_t*w=j.w;size_t nw=j.nw;int fromsrc=!w;if(fromsrc&&!gx_spirv(j.src,1,&w,&nw)){free(j.src);InterlockedExchange(&j.e->st,3);continue;}free(j.src);
   j.e->m=module(w,nw);{extern uint64_t g_spc_tb;g_spc_tb+=rt_tb()-t0;}
   if(fromsrc){EnterCriticalSection(&fcs);if(!spv_out){spv_out=fopen(spv_path,"ab");if(spv_out){fseek(spv_out,0,SEEK_END);if(ftell(spv_out)==0)fwrite(&spv_key,8,1,spv_out);}}
    if(spv_out){uint32_t hd[2]={0x56505354u,(uint32_t)nw};fwrite(hd,4,2,spv_out);fwrite(&j.e->h,8,1,spv_out);fwrite(w,4,nw,spv_out);fflush(spv_out);}LeaveCriticalSection(&fcs);}free(w);
   InterlockedExchange(&j.e->st,j.e->m?2:3);}
  else{PE*e=pe_slot(j.pk);VkPipeline p=make_pipe(vs_main,j.e->m,pl_main,1,j.bk,VK_FORMAT_R8G8B8A8_UNORM,ms,0);e->p=p;InterlockedExchange(&e->st,p?2:3);}}}
static void vk_spec_start(uint64_t key){spv_key=key^(((uint64_t)props.vendorID<<32)|props.deviceID);
 GetModuleFileNameA(0,spv_path,MAX_PATH);{char*s=strrchr(spv_path,'\\');if(s)s[1]=0;}strcat(spv_path,"shadercache");CreateDirectoryA(spv_path,0);strcat(spv_path,"\\vk_spv.bin");
 int nl=0;FILE*f=fopen(spv_path,"rb");if(f){fseek(f,0,SEEK_END);long sz=ftell(f);fseek(f,0,SEEK_SET);uint8_t*d=malloc(sz>0?sz:1);long rd=(long)fread(d,1,sz,f);fclose(f);
  if(rd>=8&&*(uint64_t*)d==spv_key){long o=8;while(o+16<=rd){uint32_t*hd=(uint32_t*)(d+o);if(hd[0]!=0x56505354u||o+16+(long)hd[1]*4>rd)break;uint64_t h=*(uint64_t*)(d+o+8);
    SPV*e=sp_slot(h);if(e&&!e->h&&nspv<8000){e->h=h;e->st=1;e->idx=nspv;spv_idx[nspv++]=e;uint32_t*w=malloc(hd[1]*4);memcpy(w,d+o+16,hd[1]*4);JOB j={0,e,0,w,hd[1]};jpush(j);nl++;}o+=16+hd[1]*4;}
   if(o<rd){FILE*w=fopen(spv_path,"wb");if(w){fwrite(d,1,o,w);fclose(w);}}}
  else DeleteFileA(spv_path);free(d);}
 sp_on=1;fprintf(stderr,"[spec] vulkan, %d cached\n",nl);}
static void vk_spec_build(uint64_t h,const char*src,int early,int boot){(void)boot;if(!sp_on)return;SPV*e=sp_slot(h);if(!e||(e->h==h&&e->st))return;if(nspv>=8000)return;
 e->h=h;e->st=1;e->idx=nspv;spv_idx[nspv++]=e;JOB j={0,e,_strdup(src),0,0,0,0,early};jpush(j);}
static int vk_spec_state(uint64_t h){SPV*e=sp_slot(h);if(!e||e->h!=h)return 0;LONG s=e->st;return s==1?0:(int)s;}

/* ---------- swapchain ---------- */
static VkSwapchainKHR sc;static VkImage sc_img[8];static VkImageView sc_view[8];static uint32_t sc_n,sc_w,sc_h;static VkImageLayout sc_lay[8];static VkPresentModeKHR pmode;
static int make_swapchain(uint32_t w,uint32_t h){vkDeviceWaitIdle(dev);done_serial=cur_serial-1;VkSurfaceCapabilitiesKHR cap;vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd,surf,&cap);
 if(cap.currentExtent.width!=0xFFFFFFFFu){w=cap.currentExtent.width;h=cap.currentExtent.height;}if(!w||!h)return 0;
 uint32_t n=cap.minImageCount+1;if(cap.maxImageCount&&n>cap.maxImageCount)n=cap.maxImageCount;if(n>8)n=8;
 VkSwapchainCreateInfoKHR ci={VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};ci.surface=surf;ci.minImageCount=n;ci.imageFormat=sc_fmt;ci.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
 ci.imageExtent.width=w;ci.imageExtent.height=h;ci.imageArrayLayers=1;ci.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;ci.preTransform=cap.currentTransform;
 ci.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;ci.presentMode=pmode;ci.clipped=VK_TRUE;ci.oldSwapchain=sc;VkSwapchainKHR ns;if(vkCreateSwapchainKHR(dev,&ci,0,&ns)!=VK_SUCCESS)return 0;
 for(uint32_t i=0;i<sc_n;i++)vkDestroyImageView(dev,sc_view[i],0);if(sc)vkDestroySwapchainKHR(dev,sc,0);sc=ns;sc_n=8;vkGetSwapchainImagesKHR(dev,sc,&sc_n,sc_img);
 for(uint32_t i=0;i<sc_n;i++){VkImageViewCreateInfo vi={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,0,0,sc_img[i],VK_IMAGE_VIEW_TYPE_2D,sc_fmt};vi.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;vi.subresourceRange.levelCount=1;vi.subresourceRange.layerCount=1;
  vkCreateImageView(dev,&vi,0,&sc_view[i]);sc_lay[i]=VK_IMAGE_LAYOUT_UNDEFINED;}sc_w=w;sc_h=h;return 1;}

/* ---------- init ---------- */
static VkSampler s_lin;static VT dummy;static HWND hwnd;
static int vk_init(HWND h,int s,int msaa){hwnd=h;scale=s;EW=640*s;EH=528*s;if(getenv("TVC_NOVK"))return 0;
 HMODULE lib=LoadLibraryA("vulkan-1.dll");if(!lib)return 0;vkGetInstanceProcAddr=(PFN_vkGetInstanceProcAddr)(void*)GetProcAddress(lib,"vkGetInstanceProcAddr");if(!vkGetInstanceProcAddr)return 0;
#define LG(n) n=(PFN_##n)(void*)vkGetInstanceProcAddr(0,#n);
 VK_FUNCS(LG);if(!vkCreateInstance||!vkEnumerateInstanceVersion)return 0;uint32_t iv=0;vkEnumerateInstanceVersion(&iv);if(iv<VK_API_VERSION_1_3){fprintf(stderr,"[vk] instance 1.%u < 1.3\n",VK_API_VERSION_MINOR(iv));return 0;}
 VkApplicationInfo app={VK_STRUCTURE_TYPE_APPLICATION_INFO,0,"TvC Stars",1,"tvc",1,VK_API_VERSION_1_3};const char*iext[2]={"VK_KHR_surface","VK_KHR_win32_surface"};
 const char*iext3[3]={"VK_KHR_surface","VK_KHR_win32_surface","VK_EXT_debug_utils"};
 VkDebugUtilsMessengerCreateInfoEXT dmi={VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};dmi.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;dmi.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT;dmi.pfnUserCallback=dbg_cb;
 int dbgu=1;VkInstanceCreateInfo ici={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,&dmi,0,&app,0,0,3,iext3};if(getenv("TVC_VKNODIAG")||vkCreateInstance(&ici,0,&inst)!=VK_SUCCESS){dbgu=0;ici.pNext=0;ici.enabledExtensionCount=2;ici.ppEnabledExtensionNames=iext;CHK(vkCreateInstance(&ici,0,&inst));}
#define LI(n) n=(PFN_##n)(void*)vkGetInstanceProcAddr(inst,#n);if(!n){fprintf(stderr,"[vk] missing %s\n",#n);return 0;}
 VK_IFUNCS(LI);
 if(dbgu){PFN_vkCreateDebugUtilsMessengerEXT cm=(PFN_vkCreateDebugUtilsMessengerEXT)(void*)vkGetInstanceProcAddr(inst,"vkCreateDebugUtilsMessengerEXT");VkDebugUtilsMessengerEXT m;if(!cm||cm(inst,&dmi,0,&m)!=VK_SUCCESS)dbgu=0;}
 VkWin32SurfaceCreateInfoKHR wci={VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,0,0,GetModuleHandleA(0),hwnd};CHK(vkCreateWin32SurfaceKHR(inst,&wci,0,&surf));
 /* device: prefer discrete, needs 1.3 + push descriptors + a graphics queue that presents */
 uint32_t np=16;VkPhysicalDevice pds[16];vkEnumeratePhysicalDevices(inst,&np,pds);int best=-1,bs=-1;
 for(uint32_t i=0;i<np;i++){VkPhysicalDeviceProperties p;vkGetPhysicalDeviceProperties(pds[i],&p);if(p.apiVersion<VK_API_VERSION_1_3)continue;
  uint32_t ne=0;vkEnumerateDeviceExtensionProperties(pds[i],0,&ne,0);VkExtensionProperties*ep=malloc(ne*sizeof*ep);vkEnumerateDeviceExtensionProperties(pds[i],0,&ne,ep);int pdx=0,swx=0;
  for(uint32_t k=0;k<ne;k++){if(!strcmp(ep[k].extensionName,"VK_KHR_push_descriptor"))pdx=1;if(!strcmp(ep[k].extensionName,"VK_KHR_swapchain"))swx=1;}free(ep);if(!pdx||!swx)continue;
  uint32_t nq=16;VkQueueFamilyProperties qp[16];vkGetPhysicalDeviceQueueFamilyProperties(pds[i],&nq,qp);int qq=-1;
  for(uint32_t k=0;k<nq;k++){VkBool32 sup=0;vkGetPhysicalDeviceSurfaceSupportKHR(pds[i],k,surf,&sup);if((qp[k].queueFlags&VK_QUEUE_GRAPHICS_BIT)&&sup){qq=(int)k;break;}}if(qq<0)continue;
  int sco=p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?3:p.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU?2:1;if(sco>bs){bs=sco;best=(int)i;qf=(uint32_t)qq;}}
 if(best<0){fprintf(stderr,"[vk] no suitable device\n");return 0;}pd=pds[best];vkGetPhysicalDeviceProperties(pd,&props);vkGetPhysicalDeviceMemoryProperties(pd,&mprops);
 VkPhysicalDeviceVulkan13Features f13={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};VkPhysicalDeviceFeatures2 f2={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&f13};vkGetPhysicalDeviceFeatures2(pd,&f2);
 if(!f13.dynamicRendering||!f13.synchronization2){fprintf(stderr,"[vk] missing dynamic rendering/sync2\n");return 0;}
 VkPhysicalDeviceVulkan13Features e13={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};e13.dynamicRendering=1;e13.synchronization2=1;
 VkPhysicalDeviceFeatures2 e2={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&e13};e2.features.samplerAnisotropy=f2.features.samplerAnisotropy;e2.features.robustBufferAccess=f2.features.robustBufferAccess;e13.robustImageAccess=f13.robustImageAccess;   /* out-of-range reads return 0 instead of faulting the GPU */
 e2.features.shaderSampledImageArrayDynamicIndexing=f2.features.shaderSampledImageArrayDynamicIndexing;
 float pri=1;VkDeviceQueueCreateInfo qci={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,0,0,qf,1,&pri};const char*dext[5]={"VK_KHR_swapchain","VK_KHR_push_descriptor","VK_NV_device_diagnostic_checkpoints"};int hasf=0,hasab=0;
 {uint32_t ne=0;vkEnumerateDeviceExtensionProperties(pd,0,&ne,0);VkExtensionProperties*ep=malloc(ne*sizeof*ep);vkEnumerateDeviceExtensionProperties(pd,0,&ne,ep);for(uint32_t k=0;k<ne;k++){if(!strcmp(ep[k].extensionName,dext[2]))vk_ckp=1;if(!strcmp(ep[k].extensionName,"VK_EXT_device_fault"))hasf=1;if(!strcmp(ep[k].extensionName,"VK_EXT_device_address_binding_report"))hasab=1;}free(ep);}
 uint32_t ndx=2;if(vk_ckp)dext[ndx++]=dext[2];if(getenv("TVC_VKNODIAG"))hasf=hasab=0;
 VkPhysicalDeviceFaultFeaturesEXT ff={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};VkPhysicalDeviceAddressBindingReportFeaturesEXT abf={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT};
 if(hasf){dext[ndx++]="VK_EXT_device_fault";ff.deviceFault=1;ff.pNext=e13.pNext;e13.pNext=&ff;vk_dfault=1;}
 if(hasab&&dbgu){dext[ndx++]="VK_EXT_device_address_binding_report";abf.reportAddressBinding=1;abf.pNext=e13.pNext;e13.pNext=&abf;}
 VkDeviceCreateInfo dci={VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&e2,0,1,&qci,0,0,ndx,dext,0};CHK(vkCreateDevice(pd,&dci,0,&dev));
#define LD(n) n=(PFN_##n)(void*)vkGetDeviceProcAddr(dev,#n);if(!n){fprintf(stderr,"[vk] missing %s\n",#n);return 0;}
 VK_DFUNCS(LD);vkGetDeviceQueue(dev,qf,0,&q);if(vk_dfault)pFault=(PFN_vkGetDeviceFaultInfoEXT)(void*)vkGetDeviceProcAddr(dev,"vkGetDeviceFaultInfoEXT");if(vk_ckp){pSetCkp=(PFN_vkCmdSetCheckpointNV)(void*)vkGetDeviceProcAddr(dev,"vkCmdSetCheckpointNV");pGetCkp=(PFN_vkGetQueueCheckpointDataNV)(void*)vkGetDeviceProcAddr(dev,"vkGetQueueCheckpointDataNV");if(!pSetCkp||!pGetCkp)vk_ckp=0;}
 fprintf(stderr,"[vk] robust buffers %d images %d checkpoints %d fault %d bindlog %d\n",(int)f2.features.robustBufferAccess,(int)f13.robustImageAccess,vk_ckp,vk_dfault,hasab&&dbgu);
 snprintf(gpu_s,sizeof gpu_s,"%s / Vulkan %u.%u.%u",props.deviceName,VK_API_VERSION_MAJOR(props.apiVersion),VK_API_VERSION_MINOR(props.apiVersion),VK_API_VERSION_PATCH(props.apiVersion));
 max_aniso=f2.features.samplerAnisotropy?props.limits.maxSamplerAnisotropy:1;ub_al=props.limits.minUniformBufferOffsetAlignment;sb_al=props.limits.minStorageBufferOffsetAlignment;if(ub_al<16)ub_al=16;if(sb_al<16)sb_al=16;
 {VkSampleCountFlags ok=props.limits.framebufferColorSampleCounts&props.limits.framebufferDepthSampleCounts;int m=msaa<1?1:msaa;while(m>1&&!(ok&(VkSampleCountFlags)m))m>>=1;ms=(VkSampleCountFlagBits)m;}
 /* frames */
 VkCommandPoolCreateInfo cpi={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,0,VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,qf};VkCommandPool pool;CHK(vkCreateCommandPool(dev,&cpi,0,&pool));
 for(int i=0;i<NF;i++){VkCommandBufferAllocateInfo cai={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,0,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};CHK(vkAllocateCommandBuffers(dev,&cai,&fr[i].cb));
  VkFenceCreateInfo fci={VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,0,VK_FENCE_CREATE_SIGNALED_BIT};CHK(vkCreateFence(dev,&fci,0,&fr[i].f));VkSemaphoreCreateInfo sci={VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};CHK(vkCreateSemaphore(dev,&sci,0,&acq_sem[i]));}
 for(int i=0;i<8;i++){VkSemaphoreCreateInfo sci={VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};CHK(vkCreateSemaphore(dev,&sci,0,&ren_sem[i]));}
 /* swapchain format + present mode (never block: presents are paced to the emulated VI) */
 {uint32_t n=64;VkSurfaceFormatKHR sf[64];vkGetPhysicalDeviceSurfaceFormatsKHR(pd,surf,&n,sf);sc_fmt=sf[0].format;for(uint32_t i=0;i<n;i++)if(sf[i].format==VK_FORMAT_B8G8R8A8_UNORM||sf[i].format==VK_FORMAT_R8G8B8A8_UNORM){sc_fmt=sf[i].format;break;}
  uint32_t nm=16;VkPresentModeKHR pm[16];vkGetPhysicalDeviceSurfacePresentModesKHR(pd,surf,&nm,pm);pmode=VK_PRESENT_MODE_FIFO_KHR;
  for(uint32_t i=0;i<nm;i++)if(pm[i]==VK_PRESENT_MODE_IMMEDIATE_KHR)pmode=pm[i];for(uint32_t i=0;i<nm;i++)if(pm[i]==VK_PRESENT_MODE_MAILBOX_KHR)pmode=pm[i];}
 RECT r;GetClientRect(hwnd,&r);if(!make_swapchain((uint32_t)r.right,(uint32_t)r.bottom))return 0;
 /* rings */
 if(!ring_init(&rv,64ull<<20,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)||!ring_init(&ri,32ull<<20,VK_BUFFER_USAGE_INDEX_BUFFER_BIT)||
    !ring_init(&ru,32ull<<20,VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)||!ring_init(&rs,96ull<<20,VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT))return 0;
 /* EFB */
 VkImageUsageFlags cu=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|(ms==VK_SAMPLE_COUNT_1_BIT?VK_IMAGE_USAGE_SAMPLED_BIT:0);
 if(!img_make(&efb_c,VK_FORMAT_R8G8B8A8_UNORM,EW,EH,1,ms,cu,VK_IMAGE_ASPECT_COLOR_BIT,0)||!img_make(&efb_d,VK_FORMAT_D32_SFLOAT,EW,EH,1,ms,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT,0))return 0;
 if(ms!=VK_SAMPLE_COUNT_1_BIT&&!img_make(&efb_r,VK_FORMAT_R8G8B8A8_UNORM,EW,EH,1,VK_SAMPLE_COUNT_1_BIT,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_IMAGE_ASPECT_COLOR_BIT,0))return 0;
 if(!img_make(&dummy,VK_FORMAT_R8G8B8A8_UNORM,1,1,1,VK_SAMPLE_COUNT_1_BIT,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_IMAGE_ASPECT_COLOR_BIT,0))return 0;
 /* layouts */
 {VkDescriptorSetLayoutBinding b[3]={{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT},{1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT},{2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,8,VK_SHADER_STAGE_FRAGMENT_BIT}};
  VkDescriptorSetLayoutCreateInfo li={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,0,VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,3,b};CHK(vkCreateDescriptorSetLayout(dev,&li,0,&dsl_main));
  VkPipelineLayoutCreateInfo pli={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,0,0,1,&dsl_main};CHK(vkCreatePipelineLayout(dev,&pli,0,&pl_main));
  VkDescriptorSetLayoutBinding b1={0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT};VkDescriptorSetLayoutCreateInfo l1={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,0,VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,1,&b1};
  CHK(vkCreateDescriptorSetLayout(dev,&l1,0,&dsl_post));VkPushConstantRange pr={VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,32};VkPipelineLayoutCreateInfo pl1={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,0,0,1,&dsl_post,1,&pr};CHK(vkCreatePipelineLayout(dev,&pl1,0,&pl_post));}
 {VkSamplerCreateInfo si={VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};si.magFilter=si.minFilter=VK_FILTER_LINEAR;si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;CHK(vkCreateSampler(dev,&si,0,&s_lin));}
 /* pipeline cache */
 GetModuleFileNameA(0,pc_path,MAX_PATH);{char*sl=strrchr(pc_path,'\\');if(sl)sl[1]=0;}strcat(pc_path,"shadercache");CreateDirectoryA(pc_path,0);strcat(pc_path,"\\vk_pipe.bin");
 {void*d=0;size_t n=0;FILE*f=fopen(pc_path,"rb");if(f){fseek(f,0,SEEK_END);n=(size_t)ftell(f);fseek(f,0,SEEK_SET);d=malloc(n?n:1);n=fread(d,1,n,f);fclose(f);}
  VkPipelineCacheCreateInfo ci={VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,0,0,n,d};if(vkCreatePipelineCache(dev,&ci,0,&pcache)!=VK_SUCCESS){ci.initialDataSize=0;CHK(vkCreatePipelineCache(dev,&ci,0,&pcache));}free(d);}
  vs_main=glsl_module(gx_vs_src(1),GLSLANG_STAGE_VERTEX);fs_uber[0]=glsl_module(gx_fs_src(1,0),GLSLANG_STAGE_FRAGMENT);fs_uber[1]=glsl_module(gx_fs_src(1,1),GLSLANG_STAGE_FRAGMENT);
 vs_post=glsl_module(gx_post_src(1,0),GLSLANG_STAGE_VERTEX);fs_conv=glsl_module(gx_post_src(1,1),GLSLANG_STAGE_FRAGMENT);fs_pres=glsl_module(gx_post_src(1,2),GLSLANG_STAGE_FRAGMENT);fs_menu=glsl_module(gx_post_src(1,3),GLSLANG_STAGE_FRAGMENT);
 if(!vs_main||!fs_uber[0]||!fs_uber[1]||!vs_post||!fs_conv||!fs_pres||!fs_menu)return 0;
 p_conv=make_pipe(vs_post,fs_conv,pl_post,0,0,VK_FORMAT_R8G8B8A8_UNORM,VK_SAMPLE_COUNT_1_BIT,0);p_pres=make_pipe(vs_post,fs_pres,pl_post,0,0,sc_fmt,VK_SAMPLE_COUNT_1_BIT,0);p_menu=make_pipe(vs_post,fs_menu,pl_post,0,0,sc_fmt,VK_SAMPLE_COUNT_1_BIT,1);
 if(!p_conv||!p_pres||!p_menu)return 0;
 InitializeCriticalSection(&jcs);InitializeConditionVariable(&jcv);InitializeCriticalSection(&fcs);
 {SYSTEM_INFO si;GetSystemInfo(&si);int nw=(int)si.dwNumberOfProcessors-2;if(nw<1)nw=1;if(nw>6)nw=6;for(int i=0;i<nw;i++){HANDLE t=CreateThread(0,0,worker,0,0,0);SetThreadPriority(t,THREAD_PRIORITY_BELOW_NORMAL);CloseHandle(t);}}
 /* first frame */
 fi=0;cb=fr[0].cb;cb_begin();
 {uint32_t white=0xFFFFFFFFu;VkDeviceSize o=ring_put(&rs,&white,4,16);barrier(dummy.img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,1);
  VkBufferImageCopy c={o,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{1,1,1}};vkCmdCopyBufferToImage(cb,rs.b,dummy.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&c);
  barrier(dummy.img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,0,1);dummy.lay=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;}
 /* clear EFB once */
 begin_rp();{VkClearAttachment ca[2]={{VK_IMAGE_ASPECT_COLOR_BIT,0},{VK_IMAGE_ASPECT_DEPTH_BIT,0}};ca[1].clearValue.depthStencil.depth=1;VkClearRect cr={{{0,0},{(uint32_t)EW,(uint32_t)EH}},0,1};vkCmdClearAttachments(cb,2,ca,1,&cr);}
 fprintf(stderr,"[vk] %s, msaa %d, %s, %s\n",gpu_s,(int)ms,pmode==VK_PRESENT_MODE_MAILBOX_KHR?"mailbox":pmode==VK_PRESENT_MODE_IMMEDIATE_KHR?"immediate":"fifo",mem_type(~0u,7,0)>=0?"rebar":"no rebar");
 return 1;}
static const char*vk_gpu(void){return gpu_s;}

/* ---------- textures ---------- */
static VT*tget(uint32_t t){return &vt[t];}
static uint32_t vk_tex_alloc(uint32_t t,int w,int h,int lv,int fmt){thr_chk("tex_alloc");if(!t){if(nvfree)t=vfree[--nvfree];else{if(!vt){vtcap=1<<17;vt=calloc(vtcap,sizeof(VT));}if(nvt+1>=vtcap){static int w;if(!w++)fprintf(stderr,"[vk] texture table full\n");return 0;}t=++nvt;   /* fixed table: VT pointers held across an alloc stay valid (a realloc here left them dangling -> freed images reached the GPU -> device lost) */}memset(&vt[t],0,sizeof(VT));}
 VT*x=tget(t);if(x->img&&x->w==w&&x->h==h&&x->lv==lv&&x->fmt==fmt)return t;
 if(x->img){GB g={0};g.img=x->img;g.view=x->view;g.al=x->al;garbage(g);}memset(x,0,sizeof*x);
 if(!img_make(x,fmt==1?VK_FORMAT_R8_UNORM:VK_FORMAT_R8G8B8A8_UNORM,w,h,lv,VK_SAMPLE_COUNT_1_BIT,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT,fmt==1)){
  fprintf(stderr,"[vk] texture %dx%d failed\n",w,h);memset(x,0,sizeof*x);}x->fmt=fmt;return t;}
static void vk_tex_upload(uint32_t t,int lvl,int w,int h,const void*px,int bgra,int stride){thr_chk("tex_upload");VT*x=tget(t);if(!x->img)return;int bpp=x->fmt==1?1:4;if(!stride)stride=w;
 VkDeviceSize n=(VkDeviceSize)w*h*bpp;if(n>rs.sz/3){fprintf(stderr,"[vk] texture too big %dx%d\n",w,h);return;}VkDeviceSize o=ring_put(&rs,0,n,16);uint8_t*d=rs.p+o;const uint8_t*s=px;ck_mark(cb,3,t,(uint32_t)(w<<16|h));
 for(int y=0;y<h;y++){const uint8_t*sr=s+(size_t)y*stride*bpp;uint8_t*dr=d+(size_t)y*w*bpp;if(bgra&&bpp==4){for(int i=0;i<w;i++){dr[i*4]=sr[i*4+2];dr[i*4+1]=sr[i*4+1];dr[i*4+2]=sr[i*4];dr[i*4+3]=sr[i*4+3];}}else memcpy(dr,sr,(size_t)w*bpp);}
 end_rp();barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,x->lay==VK_IMAGE_LAYOUT_UNDEFINED?VK_IMAGE_LAYOUT_UNDEFINED:x->lay,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,lvl,1);
 VkBufferImageCopy c={o,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,(uint32_t)lvl,0,1},{0,0,0},{(uint32_t)w,(uint32_t)h,1}};vkCmdCopyBufferToImage(cb,rs.b,x->img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&c);
 /* the whole image is kept in one layout: levels not uploaded yet are only ever read after their own upload */
 barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,lvl,1);
 if(x->lay==VK_IMAGE_LAYOUT_UNDEFINED&&x->lv>1){for(int l=0;l<x->lv;l++)if(l!=lvl)barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,l,1);}
 x->lay=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;}
static void vk_tex_mips(uint32_t t){thr_chk("tex_mips");VT*x=tget(t);if(!x->img||x->lv<2)return;ck_mark(cb,4,t,(uint32_t)x->lv);end_rp();int w=x->w,h=x->h;
 barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,x->lay,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,1);
 for(int l=1;l<x->lv;l++){int nw=w>1?w/2:1,nh=h>1?h/2:1;barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,l,1);
  VkImageBlit b={{VK_IMAGE_ASPECT_COLOR_BIT,(uint32_t)l-1,0,1},{{0,0,0},{w,h,1}},{VK_IMAGE_ASPECT_COLOR_BIT,(uint32_t)l,0,1},{{0,0,0},{nw,nh,1}}};
  vkCmdBlitImage(cb,x->img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,x->img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&b,VK_FILTER_LINEAR);
  barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,l,1);w=nw;h=nh;}
 barrier(x->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,0,-1);x->lay=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;}

/* ---------- samplers ---------- */
static VkSampler sampler(const RSamp*s){uint64_t key=0;memcpy(&key,s,8);key^=(uint64_t)s->maxl<<56;static struct{uint64_t k;VkSampler s;}sc2[1024];uint32_t hh=(uint32_t)((key*0x9E3779B97F4A7C15ull)>>54);
 for(int t=0;t<1024;t++){uint32_t qq=(hh+t)&1023;if(sc2[qq].s&&sc2[qq].k==key)return sc2[qq].s;if(!sc2[qq].s){static const VkSamplerAddressMode wr[3]={VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,VK_SAMPLER_ADDRESS_MODE_REPEAT,VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT};
   VkSamplerCreateInfo si={VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};si.magFilter=s->mag?VK_FILTER_LINEAR:VK_FILTER_NEAREST;si.minFilter=s->min?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
   si.mipmapMode=s->mip==2?VK_SAMPLER_MIPMAP_MODE_LINEAR:VK_SAMPLER_MIPMAP_MODE_NEAREST;si.addressModeU=wr[s->ws];si.addressModeV=wr[s->wt];si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   if(s->mip){si.minLod=s->minl/16.f;si.maxLod=s->maxl/16.f;si.mipLodBias=s->bias/32.f;}else{si.minLod=0;si.maxLod=0;}
   if(s->aniso>1&&max_aniso>1){si.anisotropyEnable=1;si.maxAnisotropy=s->aniso<max_aniso?s->aniso:max_aniso;}
   VkSampler smp=0;vkCreateSampler(dev,&si,0,&smp);sc2[qq].k=key;sc2[qq].s=smp;return smp;}}return s_lin;}

/* ---------- draw ---------- */
static VkPipeline cur_p;static int dyn_valid;static uint8_t d_cull=255,d_zen=255,d_zw=255,d_zf=255;static float d_bc=-1;static VkViewport d_vp;static VkRect2D d_sc;
static void invalidate(void){cur_p=0;dyn_valid=0;d_cull=d_zen=d_zw=d_zf=255;d_bc=-1;}
static VkPipeline main_pipe(const RDraw*d){uint32_t bk=bkey(&d->s);
 if(d->spec){SPV*e=sp_slot(d->spec);if(e&&e->h==d->spec&&e->st==2){uint64_t k=((uint64_t)(e->idx+2)<<32)|bk;PE*p=pe_slot(k);
   if(p){if(p->k==k){if(p->st==2)return p->p;}else{p->k=k;p->st=1;JOB j={1,e,0,0,0,k,bk,0};jpush(j);}}}}
 uint64_t k=((uint64_t)d->s.early<<32)|bk;PE*p=pe_slot(k);if(!p)return 0;
 if(p->k!=k){p->k=k;p->p=make_pipe(vs_main,fs_uber[d->s.early],pl_main,1,bk,VK_FORMAT_R8G8B8A8_UNORM,ms,0);p->st=2;}return p->p;}
static void vk_draw(const RDraw*d){thr_chk("draw");VkPipeline p=main_pipe(d);if(!p)return;
 VkDescriptorImageInfo ii[8];for(int n=0;n<8;n++){VT*t=(d->tmask&(1u<<n))&&d->tex[n]?tget(d->tex[n]):&dummy;if(!t->img||t->lay!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL){if(t==&efb_c||t==&efb_r)t=&dummy;else if(t->img)to_layout(t,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);else t=&dummy;}
  ii[n].sampler=(d->tmask&(1u<<n))?sampler(&d->smp[n]):s_lin;ii[n].imageView=t->view;ii[n].imageLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;}
 static VkDeviceSize xo,uo;static UB last;static int have;
 if(d->xf_dirty||!have)xo=ring_put(&ru,d->xf,0x700*4,sb_al);
 if(!have||memcmp(&last,d->u,sizeof(UB))){memcpy(&last,d->u,sizeof(UB));uo=ring_put(&ru,d->u,sizeof(UB),ub_al);}have=1;
 VkDeviceSize vo=ring_put(&rv,d->vb,(VkDeviceSize)d->nv*sizeof(Vtx),16),io=ring_put(&ri,d->ib,(VkDeviceSize)d->ni*4,16);
 begin_rp();efb_dirty=1;
 if(p!=cur_p){vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p);cur_p=p;}
 VkDescriptorBufferInfo bx={ru.b,xo,0x700*4},bu={ru.b,uo,sizeof(UB)};
 VkWriteDescriptorSet w[3]={{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,0,0,0,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,0,&bx},{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,0,0,1,0,1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,0,&bu},
  {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,0,0,2,0,8,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,ii}};vkCmdPushDescriptorSetKHR(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pl_main,0,3,w);
 const RState*s=&d->s;
 VkViewport vp={d->vp[0]*scale,(d->vp[1]+d->vp[3])*scale,d->vp[2]*scale,-d->vp[3]*scale,0,1};if(!dyn_valid||memcmp(&vp,&d_vp,sizeof vp)){vkCmdSetViewport(cb,0,1,&vp);d_vp=vp;}
 {int x0=d->sc[0]*scale,y0=d->sc[1]*scale,x1=d->sc[2]*scale,y1=d->sc[3]*scale;if(x0<0)x0=0;if(y0<0)y0=0;if(x1>EW)x1=EW;if(y1>EH)y1=EH;if(x1<x0)x1=x0;if(y1<y0)y1=y0;
  VkRect2D r={{x0,y0},{(uint32_t)(x1-x0),(uint32_t)(y1-y0)}};if(!dyn_valid||memcmp(&r,&d_sc,sizeof r)){vkCmdSetScissor(cb,0,1,&r);d_sc=r;}}
 if(!dyn_valid){static int ff=-1;if(ff<0)ff=getenv("TVC_VKFF")!=0;vkCmdSetFrontFace(cb,ff?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE);dyn_valid=1;}
 if(s->cull!=d_cull){vkCmdSetCullMode(cb,s->cull==1?VK_CULL_MODE_FRONT_BIT:s->cull==2?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE);d_cull=s->cull;}
 if(s->zen!=d_zen){vkCmdSetDepthTestEnable(cb,s->zen);d_zen=s->zen;}if(s->zwrite!=d_zw){vkCmdSetDepthWriteEnable(cb,s->zwrite);d_zw=s->zwrite;}
 if(s->zfunc!=d_zf){vkCmdSetDepthCompareOp(cb,(VkCompareOp)s->zfunc);d_zf=s->zfunc;}   /* GX compare order = Vulkan order */
 if(s->bconst!=d_bc){float bc[4]={0,0,0,s->bconst};vkCmdSetBlendConstants(cb,bc);d_bc=s->bconst;}
 vkCmdBindVertexBuffers(cb,0,1,&rv.b,&vo);vkCmdBindIndexBuffer(cb,ri.b,io,VK_INDEX_TYPE_UINT32);
 {CkI*c=ck_mark(cb,1,0,0);if(c){c->ni=d->ni;c->nv=d->nv;memcpy(c->vp,d->vp,sizeof c->vp);memcpy(c->sc,d->sc,sizeof c->sc);c->p=(uint64_t)(uintptr_t)p;c->vo=(uint64_t)vo;c->tm=d->tmask;if(d->nv<=4&&d->nv){const Vtx*v=(const Vtx*)d->vb;for(uint32_t i=0;i<d->nv;i++)memcpy(c->vp4[i],v[i].pos,12);c->mi=v[0].mi[0];if(d->xf&&c->mi<0x100)for(int j=0;j<12;j++){uint32_t w=((const uint32_t*)d->xf)[c->mi*4+j];memcpy(&c->m[j],&w,4);}}
  for(int n=0,j=0;n<8&&j<4;n++)if((d->tmask&(1u<<n))&&d->tex[n]){VT*t=tget(d->tex[n]);c->tx[j][0]=d->tex[n];c->tx[j][1]=(uint32_t)t->w;c->tx[j][2]=(uint32_t)t->h;c->tx[j][3]=(uint32_t)t->lay|((uint32_t)t->fmt<<24)|((uint32_t)t->lv<<16);j++;}}}
 vkCmdDrawIndexed(cb,d->ni,1,0,0,0);}
static void vk_clear(uint32_t rgb,uint32_t a,float z){thr_chk("clear");begin_rp();ck_mark(cb,5,rgb,a);efb_dirty=1;VkClearAttachment ca[2]={{VK_IMAGE_ASPECT_COLOR_BIT,0},{VK_IMAGE_ASPECT_DEPTH_BIT,0}};
 ca[0].clearValue.color.float32[0]=(rgb&255)/255.f;ca[0].clearValue.color.float32[1]=((rgb>>8)&255)/255.f;ca[0].clearValue.color.float32[2]=((rgb>>16)&255)/255.f;ca[0].clearValue.color.float32[3]=a/255.f;
 ca[1].clearValue.depthStencil.depth=z;VkClearRect cr={{{0,0},{(uint32_t)EW,(uint32_t)EH}},0,1};vkCmdClearAttachments(cb,2,ca,1,&cr);}
static void post(VkPipeline p,VkImageView src,const float*rect,const float*prm,VkViewport vp){if(p!=cur_p){vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p);cur_p=p;}
 VkDescriptorImageInfo ii={s_lin,src,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkWriteDescriptorSet w={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,0,0,0,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&ii};
 vkCmdPushDescriptorSetKHR(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pl_post,0,1,&w);float pc[8];memcpy(pc,rect,16);memcpy(pc+4,prm,16);vkCmdPushConstants(cb,pl_post,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,32,pc);
 vkCmdSetViewport(cb,0,1,&vp);VkRect2D r={{(int32_t)vp.x,(int32_t)vp.y},{(uint32_t)vp.width,(uint32_t)vp.height}};if(r.offset.x<0)r.offset.x=0;if(r.offset.y<0)r.offset.y=0;vkCmdSetScissor(cb,0,1,&r);vkCmdDraw(cb,3,1,0,0);invalidate();}
static uint32_t vk_efb_copy(uint32_t t,int x,int y,int w,int h,int mode,int intens,int noalpha){thr_chk("efb_copy");VT*src=efb_src();int W=w*scale,H=h*scale;t=vk_tex_alloc(t,W,H,1,0);VT*d=tget(t);if(!d->img)return t;ck_mark(cb,2,t,(uint32_t)(W<<16|H));
 end_rp();barrier(d->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,0,1);
 VkRenderingAttachmentInfo ca={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};ca.imageView=d->view;ca.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;ca.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;ca.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
 VkRenderingInfo ri2={VK_STRUCTURE_TYPE_RENDERING_INFO};ri2.renderArea.extent.width=(uint32_t)W;ri2.renderArea.extent.height=(uint32_t)H;ri2.layerCount=1;ri2.colorAttachmentCount=1;ri2.pColorAttachments=&ca;
 vkCmdBeginRendering(cb,&ri2);float rect[4]={x/640.f,y/528.f,w/640.f,h/528.f},prm[4]={(float)mode,(float)intens,(float)noalpha,0};VkViewport vp={0,0,(float)W,(float)H,0,1};post(p_conv,src->view,rect,prm,vp);vkCmdEndRendering(cb);
 barrier(d->img,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,0,1);d->lay=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;return t;}
static uint32_t menu_t;static int mn_w,mn_h;
static void vk_present(int x,int y,int w,int h,int winw,int winh,int dx,int dy,int dw,int dh,int filter,float sharp,const uint32_t*menu,int mw,int mh,int mx,int my,int menu_on){thr_chk("present");
 if(winw<=0||winh<=0)return;VT*src=efb_src();
 if(menu&&mw&&mh){menu_t=vk_tex_alloc(menu_t,mw,mh,1,0);vk_tex_upload(menu_t,0,mw,mh,menu,1,0);mn_w=mw;mn_h=mh;}
 if(!acquired){if((uint32_t)winw!=sc_w||(uint32_t)winh!=sc_h)make_swapchain((uint32_t)winw,(uint32_t)winh);
  VkResult r=vkAcquireNextImageKHR(dev,sc,~0ull,acq_sem[fi],0,&ai);if(r==VK_ERROR_OUT_OF_DATE_KHR){make_swapchain((uint32_t)winw,(uint32_t)winh);r=vkAcquireNextImageKHR(dev,sc,~0ull,acq_sem[fi],0,&ai);}
  if(r<0)return;acquired=1;acq_waited=0;}
 end_rp();barrier(sc_img[ai],VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,0,1);sc_lay[ai]=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
 VkRenderingAttachmentInfo ca={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};ca.imageView=sc_view[ai];ca.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;ca.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;ca.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
 ca.clearValue.color.float32[3]=1;VkRenderingInfo ri2={VK_STRUCTURE_TYPE_RENDERING_INFO};ri2.renderArea.extent.width=sc_w;ri2.renderArea.extent.height=sc_h;ri2.layerCount=1;ri2.colorAttachmentCount=1;ri2.pColorAttachments=&ca;
 vkCmdBeginRendering(cb,&ri2);
 {float rect[4]={x/640.f,y/528.f,w/640.f,h/528.f},prm[4]={(float)filter,sharp,0,0};VkViewport vp={(float)dx,(float)dy,(float)dw,(float)dh,0,1};post(p_pres,src->view,rect,prm,vp);}
 if(menu_on&&mn_w&&menu_t){float rect[4]={0,0,1,1},prm[4]={0};VkViewport vp={(float)mx,(float)my,(float)mn_w,(float)mn_h,0,1};post(p_menu,tget(menu_t)->view,rect,prm,vp);}
 vkCmdEndRendering(cb);}
static int kicked;
/* submit the frame (incl. the present blit) now, so the GPU renders it during the pacing wait instead of after it */
static void vk_kick(void){thr_chk("kick");if(!acquired||kicked)return;barrier(sc_img[ai],VK_IMAGE_ASPECT_COLOR_BIT,sc_lay[ai],VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,0,1);submit(1);kicked=1;}
static void vk_swap(void){thr_chk("swap");if(!acquired){/* nothing presented (minimized): just flush the work */submit(0);}
 else{if(kicked)kicked=0;else{barrier(sc_img[ai],VK_IMAGE_ASPECT_COLOR_BIT,sc_lay[ai],VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,0,1);submit(1);}
  {static int gl=-1;if(gl<0)gl=getenv("TVC_GPULATE")!=0;if(gl){/* diagnostic: is the frame finished on the GPU at present time? (late -> shown one vblank later) */
    static uint32_t n,late;static double worst;uint64_t rt_tb(void);uint64_t t0=rt_tb();int ok=vkGetFenceStatus(dev,fr[fi].f)==VK_SUCCESS;
    if(!ok){vkWaitForFences(dev,1,&fr[fi].f,VK_TRUE,1000000000ull);double ms=(rt_tb()-t0)/60750.0;if(ms>worst)worst=ms;if(ms>1.4)late++;}
    if(++n%600==0){fprintf(stderr,"[gpulate] %u/600 frames not done 1.4 ms after present time, worst %.2f ms\n",late,worst);late=0;worst=0;}}}
  VkPresentInfoKHR pi={VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};pi.waitSemaphoreCount=1;pi.pWaitSemaphores=&ren_sem[ai];pi.swapchainCount=1;pi.pSwapchains=&sc;pi.pImageIndices=&ai;
  VkResult r=vkQueuePresentKHR(q,&pi);if(r<0&&r!=VK_ERROR_OUT_OF_DATE_KHR)vk_err("present",r);if(r==VK_ERROR_OUT_OF_DATE_KHR||r==VK_SUBOPTIMAL_KHR)sc_w=0;acquired=0;}
 fi=(fi+1)%NF;cb=fr[fi].cb;wait_slot(fi);collect();cb_begin();invalidate();
 {static DWORD ls;DWORD now=GetTickCount();if(pc_new>0&&now-ls>15000){ls=now;InterlockedExchange(&pc_new,0);pcache_save();}}}
static VkBuffer rb_buf;static VkDeviceMemory rb_mem;static uint8_t*rb_ptr;static VkDeviceSize rb_size;
static int vk_readback(int W,int H,uint8_t*bgr){if(!acquired||(uint32_t)W!=sc_w||(uint32_t)H!=sc_h)return 0;VkDeviceSize n=(VkDeviceSize)W*H*4;
 if(n>rb_size){if(rb_buf){vkDeviceWaitIdle(dev);vkDestroyBuffer(dev,rb_buf,0);vkFreeMemory(dev,rb_mem,0);}VkBufferCreateInfo bi={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,0,0,n,VK_BUFFER_USAGE_TRANSFER_DST_BIT};vkCreateBuffer(dev,&bi,0,&rb_buf);
  VkMemoryRequirements mr;vkGetBufferMemoryRequirements(dev,rb_buf,&mr);int mt=mem_type(mr.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_CACHED_BIT,0);
  if(mt<0)mt=mem_type(mr.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,0);VkMemoryAllocateInfo ma={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,0,mr.size,(uint32_t)mt};
  vkAllocateMemory(dev,&ma,0,&rb_mem);vkBindBufferMemory(dev,rb_buf,rb_mem,0);vkMapMemory(dev,rb_mem,0,n,0,(void**)&rb_ptr);rb_size=n;}
 end_rp();barrier(sc_img[ai],VK_IMAGE_ASPECT_COLOR_BIT,sc_lay[ai],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,1);sc_lay[ai]=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
 VkBufferImageCopy c={0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{(uint32_t)W,(uint32_t)H,1}};vkCmdCopyImageToBuffer(cb,sc_img[ai],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb_buf,1,&c);flush_wait();
 int bgrsrc=sc_fmt==VK_FORMAT_B8G8R8A8_UNORM;for(int yy=0;yy<H;yy++){const uint8_t*s=rb_ptr+(size_t)(H-1-yy)*W*4;uint8_t*d=bgr+(size_t)yy*W*3;
  for(int i=0;i<W;i++){if(bgrsrc){d[i*3]=s[i*4];d[i*3+1]=s[i*4+1];d[i*3+2]=s[i*4+2];}else{d[i*3]=s[i*4+2];d[i*3+1]=s[i*4+1];d[i*3+2]=s[i*4];}}}return 1;}
const RB rb_vk={"Vulkan",vk_init,vk_gpu,vk_tex_alloc,vk_tex_upload,vk_tex_mips,vk_draw,vk_clear,vk_efb_copy,vk_present,vk_swap,vk_readback,vk_spec_start,vk_spec_build,vk_spec_state,vk_kick};
#endif

/* device lost: release the window so another backend can take it (the lost device itself is abandoned) */
void vk_lost_release(void){for(uint32_t i=0;i<sc_n;i++)vkDestroyImageView(dev,sc_view[i],0);if(sc)vkDestroySwapchainKHR(dev,sc,0);sc=0;sc_n=0;if(surf)vkDestroySurfaceKHR(inst,surf,0);surf=0;}

static void obj_name(uint64_t h,char*o){sprintf(o,"?");if(!h)return;for(uint32_t i=1;i<=nvt;i++)if((uint64_t)(uintptr_t)vt[i].img==h){sprintf(o,"tex t%u %dx%d lv%d",i,vt[i].w,vt[i].h,vt[i].lv);return;}
 for(int i=0;i<ngb;i++)if((uint64_t)(uintptr_t)gb[i].img==h){sprintf(o,"GARBAGE img (freed at serial %llu, done %llu)",(unsigned long long)gb[i].serial,(unsigned long long)done_serial);return;}
 if(h==(uint64_t)(uintptr_t)efb_c.img)sprintf(o,"efb color");else if(h==(uint64_t)(uintptr_t)efb_d.img)sprintf(o,"efb depth");else if(h==(uint64_t)(uintptr_t)efb_r.img)sprintf(o,"efb resolve");
 else if(h==(uint64_t)(uintptr_t)rv.b)sprintf(o,"ring vtx");else if(h==(uint64_t)(uintptr_t)ri.b)sprintf(o,"ring idx");else if(h==(uint64_t)(uintptr_t)ru.b)sprintf(o,"ring uni");else if(h==(uint64_t)(uintptr_t)rs.b)sprintf(o,"ring staging");}
