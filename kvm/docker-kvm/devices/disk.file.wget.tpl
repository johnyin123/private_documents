{#-本地文件DISK(wget)-#}
<disk type='file' device='disk'>
   <driver name='qemu' type='{{vm_disk_type | default("raw", true)}}' cache='none' io='native'/>
   <source file='/storage/{{ vm_last_disk }}-{{ vm_uuid }}.{{vm_disk_type | default("raw", true)}}'/>
   <backingstore/>
   <target dev='{{ vm_last_disk }}' bus='{{ vm_disk_bus | default("virtio", true) }}'/>
</disk>
